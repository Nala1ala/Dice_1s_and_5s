#include "server_structs.h"
#include <stdlib.h>     // malloc, calloc, free
#include <string.h>     // strlen, memset
#include <stdio.h>      // sprintf, snprintf, printf
#include <sys/socket.h> // socket, bind, listen, accept, send, recv
#include <unistd.h>     // close

State transitions[STATES_COUNT][EVENTS_COUNT] = {
  [ST_CONNECTED][EV_CONNECT_REQ] = ST_LOBBY,
  [ST_LOBBY][EV_LIST_ROOMS_REQ] = ST_LOBBY,
  [ST_LOBBY][EV_JOIN_ROOM_REQ] = ST_WAITING_IN_ROOM,
  [ST_LOBBY][EV_CREATE_ROOM_REQ] = ST_WAITING_IN_ROOM,
  [ST_LOBBY][EV_DISCONNECT_REQ] = ST_DISCONNECTED,
  [ST_WAITING_IN_ROOM][EV_START_GAME] = ST_PLAYER_PASSIVE,
  [ST_WAITING_IN_ROOM][EV_LEAVE_ROOM_REQ] = ST_LOBBY,
  [ST_PLAYER_ACTIVE][EV_END_TURN_REQ] = ST_PLAYER_PASSIVE,
  [ST_PLAYER_ACTIVE][EV_ROLL_DICE_REQ] = ST_PLAYER_ACTIVE,
  [ST_PLAYER_ACTIVE][EV_ROLLED_DICE] = ST_PLAYER_PASSIVE,
  [ST_PLAYER_ACTIVE][EV_CONNECTION_LOST] = ST_TEMPORARILY_DISCONNECTED,
  [ST_PLAYER_ACTIVE][EV_GAME_OVER] = ST_LOBBY,
  [ST_PLAYER_ACTIVE][EV_CHANGE_TURN] = ST_PLAYER_PASSIVE,
  [ST_PLAYER_PASSIVE][EV_CHANGE_TURN] = ST_PLAYER_PASSIVE,
  [ST_PLAYER_PASSIVE][EV_GAME_OVER] = ST_LOBBY,
  [ST_PLAYER_PASSIVE][EV_CONNECTION_LOST] = ST_TEMPORARILY_DISCONNECTED,
  [ST_GAME_OVER][EV_LEAVE_ROOM_REQ] = ST_LOBBY,
  [ST_TEMPORARILY_DISCONNECTED][EV_RECONNECT_REQ] = ST_PLAYER_PASSIVE,
  [ST_TEMPORARILY_DISCONNECTED][EV_TIMEOUT] = ST_DISCONNECTED,
};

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
  memset(player->message_buffer, 0, BUFFER_SIZE);
  memset(player->dice, 0, 6 * sizeof(int));
  memset(player->locked_dice, 0, 6 * sizeof(int));
  return player;
}

ServerContext *new_server_context(int max_players, int max_rooms) {
    ServerContext *context = malloc(sizeof(ServerContext));
    context->max_players = max_players;
    context->max_rooms = max_rooms;
    context->players = calloc(max_players, sizeof(Player));
    context->rooms = calloc(max_rooms, sizeof(Room));
    context->room_count = 1;
    context->player_count = 0;
    return context;
}

char *build_message(MessageType type, const char *payload) {
  static char message[256];

  if (strlen(payload) == 0) {
    snprintf(message, sizeof(message), "%s\n", command_table[type].command_str);
  } else {
    snprintf(message, sizeof(message), "%s|%s\n", command_table[type].command_str, payload);
  }
  
  return message;
}

int process_client_event(Player *player, Event event) {
    State next_state = allowed_transition(player->state, event);
    
    if (next_state == ST_NOT_ALLOWED) {
        printf("ERROR: Invalid transition from state %d with event %d. Disconnecting client.\n",
               player->state, event);
        char payload[256];
        snprintf(payload, sizeof(payload), "%d|Invalid transition", ERR_INVALID_TRANSITION);
        char *message = build_message(MSG_ERROR, payload);
        send(player->socket, message, strlen(message), 0);
        close(player->socket);
        player->socket = -1;
        player->state = ST_DISCONNECTED;
        return ERR_INVALID_TRANSITION;
    }
    
    player->state = next_state;
    return ERR_NONE;
}

void destroy_room(ServerContext *ctx, int room_id) {
    if (ctx == NULL || room_id <= 0 || room_id > ctx->max_rooms) return;

    if (ctx->rooms[room_id - 1] != NULL) {
        printf("Rusi se mistnost ID: %d\n", room_id);
        
        // Vynulujeme ukazatele na hráče v místnosti (nevoříme free hráče, ty řeší remove_player)
        for (int i = 0; i < ctx->rooms[room_id - 1]->capacity; i++) {
            if (ctx->rooms[room_id - 1]->players[i] != NULL) (ctx->rooms[room_id - 1]->players[i])->room_id = 0;
            ctx->rooms[room_id - 1]->players[i] = NULL;
        }
        
        free(ctx->rooms[room_id - 1]);
        ctx->rooms[room_id - 1] = NULL; // Slot je opět volný pro CreateRoomRequest
        
        if (ctx->room_count > 0) {
            ctx->room_count--;
        }
    }
}

void remove_player_from_context(ServerContext *ctx, Player *player) {
    if (ctx == NULL || player == NULL) return;

    printf("Uklizim hrace %s (ID: %d, Socket: %d)\n", 
           player->username[0] ? player->username : "Unregistered", 
           player->id, player->socket);

    if (player->room_id > 0 && player->room_id <= ctx->max_rooms) {
        Room *room = ctx->rooms[player->room_id - 1];
        if (room != NULL) {
            for (int i = 0; i < room->capacity; i++) {
                Player *play = room->players[i];

                if (play && play->id == player->id) {
                    room->players[i] = NULL;
                    room->player_count--;
                    player->room_id = 0;
                    break;
                }
            }

            if (room->player_count == 0) {
                destroy_room(ctx, room->room_id);
            }
        }
    }

    if (player->socket > 0) {
        close(player->socket);
        player->socket = -1;
    }

    for (int i = 0; i < ctx->max_players; i++) {
        if (ctx->players[i] == player) {
            free(ctx->players[i]);
            ctx->players[i] = NULL;
            if (ctx->player_count > 0) {
                ctx->player_count--;
            }
            break;
        }
    }
}

// Destroys context struct containing all players and rooms
void free_context(ServerContext **context) {
    if (context == NULL || *context == NULL) return; // sanity check

    // empty and free all individual present rooms
    for (int i = 1; i < (*context)->max_rooms; i++) {
        if ((*context)->rooms[i]) {
            destroy_room(*context, (*context)->rooms[i]->room_id);
        }
    }

    // free all individual present players
    for (int i = 0; i < (*context)->max_players; i++) {
        if ((*context)->players[i]) {
            remove_player_from_context(*context, (*context)->players[i]);
        }
    }

    free((*context)->rooms); // free dynamic arrays
    free((*context)->players);
    free(*context);
    *context = NULL;
}