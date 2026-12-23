/*
 * Main server module:
 * owns the socket event loop, receives newline-delimited protocol frames,
 * dispatches client requests, and performs activity and reconnection timeouts.
 */

#include <stdio.h>
#include <stdlib.h>
#include <arpa/inet.h>  // inet_pton, htons, struct sockaddr_in
#include <sys/socket.h> // socket, bind, listen, accept, send, recv
#include <unistd.h>     // close
#include <string.h>     // memset
#include <sys/select.h> // select
#include <errno.h>
#include <time.h>
#include <signal.h>

#include "server_structs.h"
#include "handlers.h"
#include "helper_funcs.h"
#include "logger.h"

#define BIND_ADDRESS "127.0.0.1"
#define BIND_PORT 10000
#define ACTIVITY_TIMEOUT 45
#define RECONNECT_TIMEOUT 60

volatile sig_atomic_t keep_running = 1;

/* Stops the event loop after SIGINT without interrupting work with a second signal handler. */
void handle_sigint(int sig) {
    (void)sig; // Silence compiler warnings.
    keep_running = 0;
}

/* Split a newline-delimited message into its command and optional payload. */
int parse_message_type(const char *message, MessageType *type, char *payload) {
    char *delimiter = strchr(message, '|');
    size_t type_length;

    if (delimiter) {
        type_length = (size_t)(delimiter - message);
        const char *raw_payload = delimiter + 1;
        size_t payload_length = strlen(raw_payload);

        if (payload_length >= 256) {
            return ERR_INVALID_MESSAGE; // Payload too long; do not truncate silently.
        }
       
        snprintf(payload, payload_length + 1, "%s", raw_payload);
    } else {
        type_length = strlen(message);
        payload[0] = '\0'; // No payload was provided.
    }
    
    char type_str[64];
    if (type_length == 0 || type_length >= sizeof(type_str)) {
        return ERR_INVALID_MESSAGE;
    }
    strncpy(type_str, message, type_length);
    type_str[type_length] = '\0';
    
    for (int i = 0; i < MESSAGE_TYPES_COUNT; i++) {
        if (strlen(command_table[i].command_str) == type_length && strcmp(type_str, command_table[i].command_str) == 0) {
            *type = (MessageType)i;
            return 0;
        }
    }
    
    return ERR_INVALID_MESSAGE; // Unknown message type
}

static void reject_invalid_message(ServerContext *ctx, Player *player, int err_code, const char *reason) {
    if (player->socket > 0) {
        char msg[512];
        int len = snprintf(msg, sizeof(msg), "%s|%d|%s\n",
                           command_table[MSG_ERROR].command_str, err_code, reason);
        if (len > 0 && (size_t)len < sizeof(msg)) {
            send(player->socket, msg, (size_t)len, 0);
        }
    }

    log_messagef(ctx, LOG_WARNING, "Invalid message from player %d: %s", player->id, reason);
    handle_long_disconnect(ctx, player);
}

/* Validate the command and dispatch it to its registered request handler. */
int handle_message(ServerContext *ctx, Player *player, const char *message) {
    MessageType type;
    char payload[256] = {0};
    
    if (parse_message_type(message, &type, payload) != 0) {
        printf("ERROR: Unknown message type.\n");
        reject_invalid_message(ctx, player, ERR_INVALID_MESSAGE, "Invalid or unknown message");
        return ERR_INVALID_MESSAGE; // Unknown message type
    }

    if (command_table[type].requires_payload && strlen(payload) == 0) {
        printf("ERROR: Message type '%s' requires a payload, but none was provided.\n", command_table[type].command_str);
        reject_invalid_message(ctx, player, ERR_INVALID_MESSAGE, "Missing required payload");
        return ERR_INVALID_MESSAGE; // Payload required but not provided
    }

    if (command_table[type].handler_func == NULL) {
        printf("ERROR: Message type '%s' is not allowed from the client.\n", command_table[type].command_str);
        reject_invalid_message(ctx, player, ERR_INVALID_MESSAGE, "Message not allowed from client");
        return ERR_INVALID_MESSAGE; // Handler not implemented
    }

    log_messagef(ctx, LOG_DEBUG, "Received %s from player %d.",
                 command_table[type].command_str, player->id);
    return command_table[type].handler_func(ctx, player, payload);
}

/* Read available socket data into the player's receive buffer. */
int receive_data(ServerContext *ctx, Player *player) {
    int free_space = BUFFER_SIZE - player->buffer_length - 1;
    
    // Leave room for a null terminator so the buffer remains a C string.
    if (free_space <= 0) {
        log_messagef(ctx, LOG_ERROR, "Player %d exceeded the message buffer limit.", player->id);
        printf("ERROR: Player message buffer overflow.\n");
        return -1; 
    }

    // Append available socket data after any bytes already buffered.
    ssize_t bytes_received = recv(player->socket, 
                                  player->message_buffer + player->buffer_length, 
                                  free_space, 
                                  0);
                                  
    if (bytes_received > 0) {
        player->buffer_length += bytes_received;
        player->message_buffer[player->buffer_length] = '\0'; // Keep the buffer null-terminated.
    } else if (bytes_received == 0) {
        log_messagef(ctx, LOG_INFO, "Connection closed by player %d.", player->id);
    } else {
        log_messagef(ctx, LOG_ERROR, "recv failed for player %d: %s", player->id, strerror(errno));
        perror("recv");
    }
    
    return bytes_received;
}

/* Extracts one complete newline-terminated frame and preserves bytes that follow it. */
char *extract_message(Player *player) {
    // Stop processing queued messages if a handler already disconnected this player.
    if (player->socket <= 0 || player->buffer_length <= 0) {
        return NULL;
    }

    // Search raw buffered bytes so an embedded '\0' does not hide '\n'.
    char *newline_ptr = memchr(player->message_buffer, '\n', (size_t)player->buffer_length);
    if (newline_ptr == NULL) {
        // Wait for more data when no complete message has arrived yet.
        return NULL;
    }

    // Include the newline when calculating how many buffered bytes to consume.
    size_t raw_len = (size_t)(newline_ptr - player->message_buffer);
    int message_size = (int)raw_len + 1;
    int remaining_bytes = player->buffer_length - message_size;

    char *extracted_msg = NULL;

    // Reject frames containing embedded NUL bytes by returning an empty message
    // so handle_message() sends ERROR and disconnects without changing main().
    if (memchr(player->message_buffer, '\0', raw_len) != NULL) {
        extracted_msg = malloc(1);
        if (extracted_msg != NULL) {
            extracted_msg[0] = '\0';
        }
    } else {
        // Strip an optional trailing '\r' for CRLF line endings.
        size_t copy_len = raw_len;
        if (copy_len > 0 && player->message_buffer[copy_len - 1] == '\r') {
            copy_len--;
        }

        extracted_msg = malloc(copy_len + 1);
        if (extracted_msg != NULL) {
            if (copy_len > 0) {
                memcpy(extracted_msg, player->message_buffer, copy_len);
            }
            extracted_msg[copy_len] = '\0';
        }
    }

    // Preserve any following messages by moving them to the start of the buffer.
    if (remaining_bytes > 0) {
        memmove(player->message_buffer, newline_ptr + 1, (size_t)remaining_bytes);
    }

    // Record the remaining data and restore the string terminator.
    player->buffer_length = remaining_bytes;
    player->message_buffer[player->buffer_length] = '\0';

    return extracted_msg;
}

// Find the player currently associated with a client socket.
Player* get_player_by_fd(ServerContext *ctx, int fd) {
    for (int i = 0; i < ctx->max_players; i++) {
        if (ctx->players[i] != NULL && ctx->players[i]->socket == fd) {
            return ctx->players[i];
        }
    }
    return NULL;
}

// Initialize the server and release its resources when the event loop exits.
int main(int argc, char *argv[]) {
    char *bind_address = BIND_ADDRESS;
    int bind_port = BIND_PORT;
    int max_players = 32, max_rooms = 8;

    if (argc >= 2) {
        bind_address = argv[1];
    }
    if (argc >= 3) {
        char *endptr;
        long port = strtol(argv[2], &endptr, 10);
        if (*endptr == '\0' && port > 0 && port <= 65535) {
            bind_port = (int)port;
        } else {
            fprintf(stderr, "Invalid port number: %s\n", argv[2]);
            return EXIT_FAILURE;
        }
    }
    if (argc >= 4) {
        char *endptr;
        long players = strtol(argv[3], &endptr, 10);
        if (*endptr == '\0' && players > 0 && players <= 64) {
            max_players = (int)players;
        } else {
            fprintf(stderr, "Invalid player count: %s\n", argv[3]);
            return EXIT_FAILURE;
        }
    }
    if (argc >= 5) {
        char *endptr;
        long rooms = strtol(argv[4], &endptr, 10);
        if (*endptr == '\0' && rooms > 0 && rooms <= 16) {
            max_rooms = (int)rooms;
        } else {
            fprintf(stderr, "Invalid room count: %s\n", argv[4]);
            return EXIT_FAILURE;
        }
    }

    signal(SIGINT, handle_sigint);
    signal(SIGPIPE, SIG_IGN);
    
    srand(time(NULL) ^ getpid());

    ServerContext *ctx = new_server_context(max_players, max_rooms);
    if (!ctx) {
        fprintf(stderr, "Failed to initialize server context.\n");
        return EXIT_FAILURE;
    }
    ctx->log_level = LOG_DEBUG;
    log_message(ctx, "Server context initialized.", LOG_INFO);

    int server_skt = socket(AF_INET, SOCK_STREAM, 0);
    if (server_skt < 0) {
        log_messagef(ctx, LOG_ERROR, "socket failed: %s", strerror(errno));
        perror("socket");
        exit(EXIT_FAILURE);
    }

    int optval = 1;
    if (setsockopt(server_skt, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval)) < 0) {
        log_messagef(ctx, LOG_ERROR, "setsockopt failed: %s", strerror(errno));
        perror("setsockopt");
        exit(EXIT_FAILURE);
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(bind_port);
    
    if (inet_pton(AF_INET, bind_address, &addr.sin_addr) <= 0) {
        log_messagef(ctx, LOG_ERROR, "Invalid bind address %s.", bind_address);
        perror("inet_pton");
        exit(EXIT_FAILURE);
    }

    if (bind(server_skt, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        log_messagef(ctx, LOG_ERROR, "bind failed for %s:%d: %s", bind_address, bind_port, strerror(errno));
        perror("bind");
        exit(EXIT_FAILURE);
    }

    if (listen(server_skt, 5) < 0) {
        log_messagef(ctx, LOG_ERROR, "listen failed: %s", strerror(errno));
        perror("listen");
        exit(EXIT_FAILURE);
    }

    log_messagef(ctx, LOG_INFO, "Server listening on %s:%d", bind_address, bind_port);
    printf("Listening on %s:%d\n", bind_address, bind_port);

    fd_set readfds;

    while (keep_running) {
        FD_ZERO(&readfds);

        struct timeval tv;
        tv.tv_sec = 1;
        tv.tv_usec = 0;
        
        // Always monitor the listening socket for new connections.
        FD_SET(server_skt, &readfds);
        int max_fd = server_skt;

        // Monitor each connected client's socket for incoming data.
        for (int i = 0; i < ctx->max_players; i++) {
            Player *p = ctx->players[i];
            // Only add players that currently have a valid socket.
            if (p != NULL && p->socket > 0) {
                FD_SET(p->socket, &readfds);
                if (p->socket > max_fd) {
                    max_fd = p->socket;
                }
            }
        }

        // Wait indefinitely until a socket becomes readable.
        int activity = select(max_fd + 1, &readfds, NULL, NULL, &tv);
        
        if (activity < 0) { 
            if (errno == EINTR) {
                // Signal interruption
                continue; 
            }
            log_messagef(ctx, LOG_ERROR, "select failed: %s", strerror(errno));
            perror("select");
            break; 
        }

        if (FD_ISSET(server_skt, &readfds)) {
            struct sockaddr_in client_addr;
            socklen_t client_len = sizeof(client_addr);
            int client_skt = accept(server_skt, (struct sockaddr*)&client_addr, &client_len);
            
            if (client_skt < 0) {
                log_messagef(ctx, LOG_ERROR, "accept failed: %s", strerror(errno));
                perror("accept");
                continue; // Resume the event loop after a failed accept.
            }

            log_messagef(ctx, LOG_INFO, "New client connected (FD %d).", client_skt);
            printf("New client connected (FD %d).\n", client_skt);

            // Find an unused player slot, reclaiming permanently disconnected players.
            int id = -1;
            for (int i = 0; i < ctx->max_players; i++) {
                // Use a slot that has never been assigned.
                if (ctx->players[i] == NULL) {
                    id = i;
                    break;
                }
                
                // Reuse a slot held by a permanently disconnected player.
                if (ctx->players[i]->state == ST_DISCONNECTED) {
                    remove_player_from_context(ctx, ctx->players[i]);
                    id = i;
                    break;
                }
            }

            if (id != -1) {
                Player *new_p = new_player(client_skt, id);
                if (new_p) {
                    ctx->players[id] = new_p;
                    ctx->player_count++;
                    // The client completes its handshake by sending a request.
                } else {
                    log_messagef(ctx, LOG_ERROR, "Failed to allocate memory for new player (FD %d).", client_skt);
                    printf("Failed to allocate memory for new player.\n");
                    close(client_skt);
                }
            } else {
                log_messagef(ctx, LOG_WARNING, "Server is full; rejecting connection (FD %d).", client_skt);
                printf("Server is full; rejecting connection (FD %d).\n", client_skt);
                close(client_skt);
            }
        }

        for (int i = 0; i < ctx->max_players; i++) {
            Player *p = ctx->players[i];
            
            if (p != NULL && p->socket > 0 && FD_ISSET(p->socket, &readfds)) {
                
                // Read available bytes and handle disconnects or complete messages.
                int bytes = receive_data(ctx, p);

                if (bytes <= 0) {
                    // The peer closed the connection or recv() failed.
                    log_messagef(ctx, LOG_WARNING, "Client disconnected (FD %d, ID %d).", p->socket, p->id);
                    
                    // Keep the player record so an in-game player can reconnect.
                    handle_short_disconnect(ctx, p);
                } else {
                    p->last_activity = time(NULL);
                    
                    // Process every complete newline-terminated message in the buffer.
                    char *msg_str;
                    while ((msg_str = extract_message(p)) != NULL) {
                        // Dispatch one extracted message to its handler.
                        int err = handle_message(ctx, p, msg_str);
                        if (err != ERR_NONE) {
                            log_messagef(ctx, LOG_WARNING, "Request from player %d failed with error code %d.",
                                         p->id, err);
                        }
                        /*if (err != ERR_NONE && p->socket > 0) {
                            char pl[256];
                            snprintf(pl, sizeof(pl), "%d|Received message error", err);
                            char *msg = build_message(MSG_ERROR, pl);
                            send(p->socket, msg, strlen(msg), 0);
                            handle_long_disconnect(ctx, p);
                        }*/
                        
                        // extract_message() allocates each returned message with strdup().
                        free(msg_str); 
                    }
                }
            }
        }

        time_t now = time(NULL);
        
        for (int i = 0; i < ctx->max_players; i++) {
            Player *p = ctx->players[i];
            if (p == NULL) continue;

            // Check for ghost connections (> 45s inactive)
            if (p->socket > 0 && p->state != ST_DISCONNECTED) {
                if (now - p->last_activity > 45) {
                    log_messagef(ctx, LOG_WARNING, "Player ID %d timed out. Closing socket.", p->id);
                    printf("Player ID %d Ping timed out. Closing socket.\n", p->id);
                    
                    // Disconnect inactive player
                    handle_short_disconnect(ctx, p);
                }
            }
            
            // Check reconnection limit for temporarily disconnected players
            if (p->state == ST_TEMPORARILY_DISCONNECTED) {
                if (now - p->time_disconnected > 60) {
                    log_messagef(ctx, LOG_WARNING, "Player ID %d did not return in time. Permanently disconnecting.", p->id);
                    printf("Player ID %d did not return in time. Permanently disconnecting.\n", p->id);
                    handle_long_disconnect(ctx, p);
                }
            }
        }
    }

    log_message(ctx, "Server is stopping; cleaning up resources.", LOG_INFO);
    printf("Beginning cleanup.\n");
    fflush(stdout);
    // Close the listening socket and release all remaining server state.
    close(server_skt);
    
    free_context(&ctx);
    return EXIT_SUCCESS;
}