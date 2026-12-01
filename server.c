#include <stdio.h>
#include <stdlib.h>
#include <arpa/inet.h>  // inet_pton, htons, struct sockaddr_in
#include <sys/socket.h> // socket, bind, listen, accept, send, recv
#include <unistd.h>     // close
#include <string.h>     // memset
#include <sys/select.h> // select
#include <sys/epoll.h>  // epoll_create1, epoll_ctl, epoll_even
#include <errno.h>
#include <time.h>
#include <signal.h>

#include "server_structs.h"
#include "handlers.h"
#include "helper_funcs.h"

#define BIND_ADDRESS "127.0.0.1"
#define BIND_PORT 10000
#define ACTIVITY_TIMEOUT 45
#define RECONNECT_TIMEOUT 60

volatile sig_atomic_t keep_running = 1;

/* Called when server is forcibly stopped */
void handle_sigint(int sig) {
    (void)sig; // Silence compilator warnings
    keep_running = 0;
}

/* Split a newline-delimited message into its command and optional payload. */
int parse_message_type(const char *message, MessageType *type, char *payload) {
    char *delimiter = strchr(message, '|');
    int type_length;

    if (delimiter) {
        type_length = delimiter - message;
        snprintf(payload, 256, "%s", delimiter + 1);
    } else {
        type_length = strlen(message);
        payload[0] = '\0'; // No payload was provided.
    }
    
    char type_str[64];
    if (type_length >= sizeof(type_str)) type_length = sizeof(type_str) - 1;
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

/* Validate the command and dispatch it to its registered request handler. */
int handle_message(ServerContext *ctx, Player *player, const char *message) {
    MessageType type;
    char payload[256] = {0};
    
    if (parse_message_type(message, &type, payload) != 0) {
        printf("ERROR: Unknown message type '%s'.\n", message);
        return ERR_INVALID_MESSAGE; // Unknown message type
    }

    if (command_table[type].requires_payload && strlen(payload) == 0) {
        printf("ERROR: Message type '%s' requires a payload, but none was provided.\n", command_table[type].command_str);
        return ERR_INVALID_MESSAGE; // Payload required but not provided
    }

    if (command_table[type].handler_func == NULL) {
        printf("ERROR: Message type '%s' is not allowed from the client.\n", command_table[type].command_str);
        return ERR_INVALID_MESSAGE; // Handler not implemented
    }
    
    return command_table[type].handler_func(ctx, player, payload);
}

/* Read available socket data into the player's receive buffer. */
int receive_data(Player *player) {
    int free_space = BUFFER_SIZE - player->buffer_length - 1;
    
    // Leave room for a null terminator so the buffer remains a C string.
    if (free_space <= 0) {
        printf("Critical error: Player message buffer overflow.\n");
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
        printf("Connection closed by client.\n");
    } else {
        perror("recv");
    }
    
    return bytes_received;
}

char* extract_message(Player *player) {
    // Locate the first complete, newline-terminated message.
    char *newline_ptr = strchr(player->message_buffer, '\n');
    
    if (newline_ptr == NULL) {
        // Wait for more data when no complete message has arrived yet.
        return NULL; 
    }
    
    // Replace the newline with a terminator to isolate this message.
    *newline_ptr = '\0';
    
    // Return an independent copy while retaining any later messages.
    char *extracted_msg = strdup(player->message_buffer);
    
    // Include the newline when calculating how many buffered bytes to consume.
    int message_size = (newline_ptr - player->message_buffer) + 1;
    int remaining_bytes = player->buffer_length - message_size;
    
    // Preserve any following messages by moving them to the start of the buffer.
    if (remaining_bytes > 0) {
        memmove(player->message_buffer, newline_ptr + 1, remaining_bytes);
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

void handle_short_disconnect(ServerContext *ctx, Player *p) {
    if (ctx == NULL || p == NULL) return;

    if (p->socket > 0) {
        close(p->socket);
        p->socket = -1;
    }

    if (p->room_id > 0) {
        p->state = ST_TEMPORARILY_DISCONNECTED;
        p->time_disconnected = time(NULL);

        char pl[256];
        snprintf(pl, sizeof(pl), "%d|%s", p->id, disconnect_str[SHORT_DISCONNECT]);
        char *msg = build_message(MSG_PLAYER_STATUS, pl);
        broadcast_to_room(ctx, p->room_id, msg);
    } else {
        p->state = ST_DISCONNECTED;
    }
}

void handle_long_disconnect(ServerContext *ctx, Player *p) {
    if (ctx == NULL || p == NULL) return;

    if (p->socket > 0) {
        close(p->socket);
        p->socket = -1;
    }

    if (p->room_id > 0) {
        p->state = ST_DISCONNECTED;
        p->time_disconnected = time(NULL);

        char pl[256];
        snprintf(pl, sizeof(pl), "%d|%s", p->id, disconnect_str[LONG_DISCONNECT]);
        char *msg = build_message(MSG_PLAYER_STATUS, pl);
        broadcast_to_room(ctx, p->room_id, msg);

        if (p->room_id <= ctx->max_rooms) {
            Room *room = ctx->rooms[p->room_id - 1];
            if (room != NULL) {
                int connected = 0;
                Player *last_play = NULL;
                for(int r = 0; r < room->capacity; r++) {
                    if (room->players[r] && room->players[r]->state != ST_DISCONNECTED) {
                        connected++;
                        last_play = room->players[r];
                    }
                }
                
                if (connected < 2 && last_play != NULL && room->playing) {
                    game_over(ctx, room, last_play->id);
                } else if (connected < 2) {
                    destroy_room(ctx, p->room_id);
                } else if (room->active_player == p->id) {
                    change_turn(ctx, room, p->id);
                }
            }
        }
    } else {
        p->state = ST_DISCONNECTED;
    }
}

// Initialize the server and release its resources when the event loop exits.
int main(int, char**) {
    signal(SIGINT, handle_sigint);
    signal(SIGPIPE, SIG_IGN);
    int max_players = 32, max_rooms = 8;
    srand(time(NULL) ^ getpid());

    ServerContext *ctx = new_server_context(max_players, max_rooms);
    if (!ctx) {
        fprintf(stderr, "Failed to initialize server context.\n");
        return EXIT_FAILURE;
    }

    int server_skt = socket(AF_INET, SOCK_STREAM, 0);
    if (server_skt < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }

    int optval = 1;
    if (setsockopt(server_skt, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval)) < 0) {
        perror("setsockopt");
        exit(EXIT_FAILURE);
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(BIND_PORT);
    
    if (inet_pton(AF_INET, BIND_ADDRESS, &addr.sin_addr) <= 0) {
        perror("inet_pton");
        exit(EXIT_FAILURE);
    }

    if (bind(server_skt, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind");
        exit(EXIT_FAILURE);
    }

    if (listen(server_skt, 5) < 0) {
        perror("listen");
        exit(EXIT_FAILURE);
    }

    printf("Listening on %s:%d\n", BIND_ADDRESS, BIND_PORT);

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
            perror("select");
            break; 
        }

        if (FD_ISSET(server_skt, &readfds)) {
            struct sockaddr_in client_addr;
            socklen_t client_len = sizeof(client_addr);
            int client_skt = accept(server_skt, (struct sockaddr*)&client_addr, &client_len);
            
            if (client_skt < 0) {
                perror("accept");
                continue; // Resume the event loop after a failed accept.
            }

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
                    printf("Failed to allocate memory for new player.\n");
                    close(client_skt);
                }
            } else {
                printf("Server is full; rejecting connection (FD %d).\n", client_skt);
                close(client_skt);
            }
        }

        for (int i = 0; i < ctx->max_players; i++) {
            Player *p = ctx->players[i];
            
            if (p != NULL && p->socket > 0 && FD_ISSET(p->socket, &readfds)) {
                
                // Read available bytes and handle disconnects or complete messages.
                int bytes = receive_data(p);

                if (bytes <= 0) {
                    // The peer closed the connection or recv() failed.
                    printf("Client disconnected (FD %d, ID %d).\n", p->socket, p->id);
                    
                    // Keep the player record so an in-game player can reconnect.
                    handle_short_disconnect(ctx, p);
                } else {
                    p->last_activity = time(NULL);
                    
                    // Process every complete newline-terminated message in the buffer.
                    char *msg_str;
                    while ((msg_str = extract_message(p)) != NULL) {
                        // Dispatch one extracted message to its handler.
                        printf("Received message from player %d: %s\n", p->id, msg_str);
                        fflush(stdout);
                        int err = handle_message(ctx, p, msg_str);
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
                    printf("Hrac ID %d vyprsel (Ping timeout). Zavirame socket.\n", p->id);
                    
                    // Disconnect inactive player
                    handle_short_disconnect(ctx, p);
                }
            }
            
            // Check reconnection limit for temporarily disconnected players
            if (p->state == ST_TEMPORARILY_DISCONNECTED) {
                if (now - p->time_disconnected > 60) {
                    printf("Hrac ID %d se nestihl vratit. Trvale odpojujeme.\n", p->id);
                    handle_long_disconnect(ctx, p);
                }
            }
        }
    }

    printf("[DEBUG] Beginning cleanup.\n");
    fflush(stdout);
    // Close the listening socket and release all remaining server state.
    close(server_skt);
    
    free_context(&ctx);
    return EXIT_SUCCESS;
}