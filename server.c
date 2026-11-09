#include <stdio.h>
#include <stdlib.h>
#include <arpa/inet.h>  // inet_pton, htons, struct sockaddr_in
#include <sys/socket.h> // socket, bind, listen, accept, send, recv
#include <unistd.h>     // close
#include <string.h>     // memset
#include <sys/epoll.h>  // epoll_create1, epoll_ctl, epoll_even

#include "handlers.h"
#include "server_structs.h"

#define BIND_ADDRESS "127.0.0.1"
#define BIND_PORT 10000

int PLAYER_COUNT = 0;
int ROOM_COUNT = 1; // room id 0 = Lobby


void print_states(){
  for (int i=0; i<STATES_COUNT;i++){
    printf("State: %s(%d)\n", state_str[i], i);
  }
}

void print_state(State state){
  printf("%s\n", state_str[state]);
}

int allowed_transition(State state, Event event) {
  return transitions[state][event];
}

Room *new_room(int capacity, int score_limit) {
  Room *room;
  room = malloc(sizeof(Room));
  room->capacity = capacity;
  room->score_limit = score_limit;
  room->playing = false;
  return room;
}

char *generate_session_key() {
  static char key[32];
  for (int i = 0; i < sizeof(key) - 1; i++) {
    key[i] = 'A' + (rand() % 26);
  }
  key[sizeof(key) - 1] = '\0';
  return key;
}

Player *new_player(int socket, int id) {
  Player *player;
  player = malloc(sizeof(Player));
  player->socket = socket;
  player->state = ST_CONNECTED;
  snprintf(player->session_key, sizeof(player->session_key), "%s", generate_session_key());
  player->score = 0;
  player->id = id;
  player->buffer_length = 0;
  memset(player->buffer, 0, MAX_BUFFER_SIZE);
  return player;
}

ServerContext *new_server_context(int max_players, int max_rooms) {
    ServerContext *context = malloc(sizeof(ServerContext));
    context->max_players = max_players;
    context->max_rooms = max_rooms;
    context->players = calloc(max_players, sizeof(Player));
    context->rooms = calloc(max_rooms, sizeof(Room));
    return context;
}

char *build_message(MessageType type, const char *payload) {
  static char message[256];

  if (strlen(payload) == 0) {
    snprintf(message, sizeof(message), "%s|%s\n", message_str[type]);
  } else {
    snprintf(message, sizeof(message), "%s|%s\n", message_str[type], payload);
  }
  
  return message;
}

int process_client_event(Player *player, Event event) {
    State next_state = allowed_transition(player->state, event);
    
    if (next_state == ST_NOT_ALLOWED) {
        printf("ERROR: Invalid transition from state %d with event %d. Disconnecting client.\n",
               player->state, event);
        char *payload;
        sprintf(payload, "%d|Invalid transition", ERR_INVALID_TRANSITION);
        char *message = build_message(MSG_ERROR, payload);
        send(player->socket, message, strlen(message), 0);
        close(player->socket);
        player->state = ST_DISCONNECTED;
        return ERR_INVALID_TRANSITION;
    }
    
    player->state = next_state;
    return ERR_NONE;
}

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

    if (command_table[type].payload_required && strlen(payload) == 0) {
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
    int free_space = MAX_BUFFER_SIZE - player->buffer_length - 1;
    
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
        if (ctx->players[i] != NULL && ctx->players[i]->socket_fd == fd) {
            return ctx->players[i];
        }
    }
    return NULL;
}

int main_1() {
  Room *room;

  printf("Allowed states:\n");
  print_states();

  room = new_room(6, 100);
  printf("Current game state: ");
  print_state(game->state);

  printf("Transition: %s -> %s (%d)\n", \
    state_str[game->state], \
    event_str[EV_PAUSE], \
    allowed_transition(game->state, EV_PAUSE));

  if (allowed_transition(game->state, EV_PAUSE) != ST_NOT_ALLOWED)
    game->state = allowed_transition(game->state, EV_PAUSE);

  printf("Curent game state: ");
  print_state(game->state);

  printf("Transition: %s -> %s (%d)\n", \
    state_str[game->state], \
    event_str[EV_WAIT], \
    allowed_transition(game->state, EV_WAIT));

  if (allowed_transition(game->state, EV_WAIT) != ST_NOT_ALLOWED)
    game->state = allowed_transition(game->state, EV_WAIT);

  printf("Curent game state: ");
  print_state(game->state);

  return 0;
}

int main_2(int, char**) {
    int max_players = 32, max_rooms = 8;
    ServerContext svctx = new_server_context(max_players, max_rooms);

    // vytvorime socket (pozadame system o jeho vytvreni)
    // AF_INET = IPv4, SOCK_STREAM = TCP (streamovane sluzby), 0 = vychozi protokol
    int skt = socket(AF_INET, SOCK_STREAM, 0);
    if (skt < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }

    // pripravime strukturu s adresou, na ktere chceme naslouchat
    struct sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(BIND_PORT); // htons = host to network short (prevedeni portu do sitove endianity - big-endian)
    // inet_pton = prevedeni IP adresy z textove podoby do binarni podoby
    if (inet_pton(AF_INET, BIND_ADDRESS, &addr.sin_addr) <= 0) {
        perror("inet_pton");
        exit(EXIT_FAILURE);
    }

    int optval = 1;
    // nastaveni socketu, aby se po zavreni socketu uvolnila adresa a port, na kterych naslouchal (jinak by se muselo pockat, nez by je system uvolnil)
    if (setsockopt(skt, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval)) < 0) {
        perror("setsockopt");
        exit(EXIT_FAILURE);
    }

    // priradime socketu adresu, na ktere chceme naslouchat
    // pozor, jeste neposlouchame, tady jen "svazeme" socket s adresou
    if (bind(skt, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind");
        exit(EXIT_FAILURE);
    }

    // zacneme naslouchat na socketu, ktery jsme si vytvorili a svazali s adresou
    // toto vytvori i frontu prichozich spojeni (druhy parametr, zde 5) - kolik spojeni muze cekat, nez je server ochoten je prijmout (accept)
    if (listen(skt, 5) < 0) {
        perror("listen");
        exit(EXIT_FAILURE);
    }

    printf("Listening on %s:%d\n", BIND_ADDRESS, BIND_PORT);

    int efd;
    struct epoll_event event;
    struct epoll_event *events;

    efd = epoll_create1(0);
    if (efd == -1) {
        perror("epoll_create1");
        exit(EXIT_FAILURE);
    }

    event.data.fd = skt;
    event.events = EPOLLIN;
    if (epoll_ctl(efd, EPOLL_CTL_ADD, skt, &event) == -1) {
        perror("epoll_ctl");
        exit(EXIT_FAILURE);
    }

    events = calloc(16, sizeof(event)); // staticke pole pro 16 socketu (1 server + 15 klientu)

    while (1) {

        int n = epoll_wait(efd, events, 16, -1); // ceka na udalosti na socketu, -1 = ceka donekonecna; vraci pocet socketu, na kterych doslo k udalosti (max 16); narozdil od poll() je epoll_wait() efektivnejsi pri velkem poctu socketu, protoze neprochazi cele pole socketu, ale jen ty, na kterych doslo k udalosti
        if (n == -1) {
            perror("epoll_wait");
            exit(EXIT_FAILURE);
        }

        for (int i = 0; i < n; i++) {
            if (events[i].events & EPOLLIN) {
                if (events[i].data.fd == skt) {
                    // prijmeme spojeni od klienta
                    int client_skt = accept(skt, NULL, NULL);
                    if (client_skt < 0) {
                        perror("accept");
                        exit(EXIT_FAILURE);
                    }

                    int id;
                    for (int i = 0; i < svctx.max_players; i++) {
                        if (svctx.players[i] == NULL) {
                            id = i;
                            break;
                        }

                        if ((svctx.players[i])->state == ST_DISCONNECTED) {
                            remove_player_from_context(svctx, svctx.players[i]);
                            id = i;
                            break;
                        }
                    }

                    Player *player = new_player(client_skt, id);
                    svctx.players[id] = player;
                    if(!player) close(client_skt);

                    // pridame novy socket klienta do epollu
                    event.data.fd = client_skt;
                    event.events = EPOLLIN | EPOLLRDHUP;
                    if (epoll_ctl(efd, EPOLL_CTL_ADD, client_skt, &event) == -1) {
                        perror("epoll_ctl");
                        exit(EXIT_FAILURE);
                    }
                } else {
                    // prijmeme data od klienta
                    Player *player = get_player_by_fd(ctx, active_fd);
                    if (player == NULL) continue;

                    // Odhalení výpadku spojení na úrovni TCP
                    if (events[i].events & (EPOLLRDHUP | EPOLLHUP | EPOLLERR)) {
                        epoll_ctl(epoll_fd, EPOLL_CTL_DEL, active_fd, NULL);
                        remove_player_from_context(ctx, player); // Uklidí a zavře socket
                        continue;
                    }

                    // Příchozí data k přečtení
                    if (events[i].events & EPOLLIN) {
                        int bytes = receive_data(player);
                        
                        if (bytes <= 0) {
                            // Čisté odpojení nebo chyba při čtení
                            epoll_ctl(epoll_fd, EPOLL_CTL_DEL, active_fd, NULL);
                            remove_player_from_context(ctx, player);
                        } else {
                            // Zpracování kompletních zpráv
                            char *msg;
                            while ((msg = extract_message(player)) != NULL) {
                                handle_message(ctx, player, msg);
                                free(msg); // extract_message vrací strdup, nutno uvolnit!
                            }
                        }
                    }
                }
            }
        }
    }

    close(skt);

    return 0;
}
