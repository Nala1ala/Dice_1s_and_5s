#include <stdio.h>
#include <stdlib.h>
#include <arpa/inet.h>  // inet_pton, htons, struct sockaddr_in
#include <sys/socket.h> // socket, bind, listen, accept, send, recv
#include <unistd.h>     // close
#include <string.h>     // memset
#include <sys/select.h> // select
#include <sys/epoll.h>  // epoll_create1, epoll_ctl, epoll_even
#include <errno.h>

#include "server_structs.h"
#include "handlers.h"

#define BIND_ADDRESS "127.0.0.1"
#define BIND_PORT 10000

int PLAYER_COUNT = 0;
int ROOM_COUNT = 1; // room id 0 = Lobby

int parse_message_type(const char *message, MessageType *type, char *payload) {
    char *delimiter = strchr(message, '|');
    int type_length;

    if (delimiter) {
        type_length = delimiter - message;
        snprintf(payload, 256, "%s", delimiter + 1);
    } else {
        type_length = strlen(message);
        payload[0] = '\0'; // Prázdný payload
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

int receive_data(Player *player) {
    int free_space = BUFFER_SIZE - player->buffer_length - 1;
    
    // Ochrana proti přetečení bufferu (Buffer Overflow)
    if (free_space <= 0) {
        printf("Kriticka chyba: Buffer hrace pretekl.\n");
        return -1; 
    }

    // Čteme vše, co je k dispozici, přímo na konec stávajícího bufferu
    ssize_t bytes_received = recv(player->socket, 
                                  player->message_buffer + player->buffer_length, 
                                  free_space, 
                                  0);
                                  
    if (bytes_received > 0) {
        player->buffer_length += bytes_received;
        player->message_buffer[player->buffer_length] = '\0'; // Bezpečné zakončení
    } else if (bytes_received == 0) {
        printf("Spojeni ukonceno klientem.\n");
    } else {
        perror("recv");
    }
    
    return bytes_received;
}

char* extract_message(Player *player) {
    // Najdeme první výskyt znaku nového řádku
    char *newline_ptr = strchr(player->message_buffer, '\n');
    
    if (newline_ptr == NULL) {
        // Zpráva ještě nedorazila celá (nebo je buffer prázdný).
        // Nevadí, vrátíme NULL a server se vrátí k select().
        return NULL; 
    }
    
    // Zpráva je kompletní. Nahradíme '\n' ukončovacím znakem '\0'
    *newline_ptr = '\0';
    
    // Vytvoříme kopii izolované zprávy
    char *extracted_msg = strdup(player->message_buffer);
    
    // Spočítáme velikost extrahované zprávy (včetně původního '\n')
    int message_size = (newline_ptr - player->message_buffer) + 1;
    int remaining_bytes = player->buffer_length - message_size;
    
    // Pokud v bufferu zůstala další data (např. klient poslal dvě zprávy rychle za sebou),
    // přesuneme je na začátek bufferu.
    if (remaining_bytes > 0) {
        memmove(player->message_buffer, newline_ptr + 1, remaining_bytes);
    }
    
    // Aktualizujeme délku bufferu
    player->buffer_length = remaining_bytes;
    player->message_buffer[player->buffer_length] = '\0';
    
    return extracted_msg;
}

Player* get_player_by_fd(ServerContext *ctx, int fd) {
    for (int i = 0; i < ctx->max_players; i++) {
        if (ctx->players[i] != NULL && ctx->players[i]->socket == fd) {
            return ctx->players[i];
        }
    }
    return NULL;
}

int main(int, char**) {
    int max_players = 32, max_rooms = 8;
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

    while (1) {
        FD_ZERO(&readfds);
        
        // Vzdy pridame naslouchaci socket
        FD_SET(server_skt, &readfds);
        int max_fd = server_skt;

        // Pridame do mnoziny vsechny aktivni klientske sockety
        for (int i = 0; i < ctx->max_players; i++) {
            Player *p = ctx->players[i];
            // Hráč existuje a má platný socket
            if (p != NULL && p->socket > 0) {
                FD_SET(p->socket, &readfds);
                if (p->socket > max_fd) {
                    max_fd = p->socket;
                }
            }
        }

        // Cekame na udalost (nekonecny timeout)
        int activity = select(max_fd + 1, &readfds, NULL, NULL, NULL);
        
        if (activity < 0 && errno != EINTR) { // EINTR = preruseni signalem, to obvykle ignorujeme
            perror("select");
            break; 
        }

        if (FD_ISSET(server_skt, &readfds)) {
            struct sockaddr_in client_addr;
            socklen_t client_len = sizeof(client_addr);
            int client_skt = accept(server_skt, (struct sockaddr*)&client_addr, &client_len);
            
            if (client_skt < 0) {
                perror("accept");
                continue; // Pokracujeme dal
            }

            printf("Novy klient pripojen (FD %d).\n", client_skt);

            // Hledame volne misto v poli pro noveho hrace
            int id = -1;
            for (int i = 0; i < ctx->max_players; i++) {
                // Volny slot (zcela cisty)
                if (ctx->players[i] == NULL) {
                    id = i;
                    break;
                }
                
                // Misto blokovane "mrtvym" hracem (napr. tenz co to vzdal a neni ve hre)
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
                    // Uvodni handshake muzete volat rovnou odtud, nebo cekat az posle data
                } else {
                    printf("Chyba alokace pameti pro noveho hrace.\n");
                    close(client_skt);
                }
            } else {
                printf("Server je plny, odmitam spojeni (FD %d).\n", client_skt);
                close(client_skt);
            }
        }

        for (int i = 0; i < ctx->max_players; i++) {
            Player *p = ctx->players[i];
            
            if (p != NULL && p->socket > 0 && FD_ISSET(p->socket, &readfds)) {
                
                // Prijmeme data
                int bytes = receive_data(p);

                if (bytes <= 0) {
                    // Spojeni spadlo, klient se odpojil, nebo nastala chyba recv()
                    printf("Odpojeni klienta (FD %d, ID %d).\n", p->socket, p->id);
                    
                    // Zde zavřeme socket, ale NEODSTRAŇUJEME ho hned z paměti,
                    // protože chceme, aby měl šanci se přes ST_TEMPORARILY_DISCONNECTED vrátit.
                    close(p->socket);
                    p->socket = -1;
                    
                    // Poznamka: Pokud je ve hře, prepnete na ST_TEMPORARILY_DISCONNECTED,
                    // jinak muzete prepnout rovnou na ST_DISCONNECTED.
                    if (p->room_id > 0) {
                        p->state = ST_TEMPORARILY_DISCONNECTED;
                    } else {
                        p->state = ST_DISCONNECTED;
                    }
                } else {
                    // Mame nactena data v bufferu, zkusime z nej extrahovat zpravy (ukončené '\n')
                    char *msg_str;
                    while ((msg_str = extract_message(p)) != NULL) {
                        // Zpracujeme jednu konkretni textovou zpravu
                        handle_message(ctx, p, msg_str);
                        
                        // Uvolnime pamet alokovanou pomoci strdup() uvnitr extract_message()
                        free(msg_str); 
                    }
                }
            }
        }
    }

    // Korektni ukonceni serveru (v praxi by sem mel skocit signal handler po zachyceni CTRL+C)
    close(server_skt);
    
    free_context(&ctx);
    return EXIT_SUCCESS;
}