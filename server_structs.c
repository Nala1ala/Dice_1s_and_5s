/*
 * Core server data module:
 * defines state transitions and creates, formats, and releases shared server structures.
 */

#include "server_structs.h"
#include "helper_funcs.h"
#include "logger.h"
#include <stdlib.h>     // malloc, calloc, free
#include <string.h>     // strlen, memset
#include <stdio.h>      // sprintf, snprintf, printf
#include <sys/socket.h> // socket, bind, listen, accept, send, recv
#include <unistd.h>     // close

// Map each valid player-state/event pair to its resulting state.
State transitions[STATES_COUNT][EVENTS_COUNT] = {
  [ST_CONNECTED][EV_CONNECT_REQ] = ST_LOBBY,
  [ST_LOBBY][EV_LIST_ROOMS_REQ] = ST_LOBBY,
  [ST_LOBBY][EV_JOIN_ROOM_REQ] = ST_WAITING_IN_ROOM,
  [ST_LOBBY][EV_CREATE_ROOM_REQ] = ST_WAITING_IN_ROOM,
  [ST_LOBBY][EV_DISCONNECT_REQ] = ST_DISCONNECTED,
  [ST_WAITING_IN_ROOM][EV_START_GAME] = ST_PLAYER_PASSIVE,
  [ST_WAITING_IN_ROOM][EV_LEAVE_ROOM_REQ] = ST_LOBBY,
  [ST_WAITING_IN_ROOM][EV_DISCONNECT_REQ] = ST_DISCONNECTED,
  [ST_PLAYER_ACTIVE][EV_END_TURN_REQ] = ST_PLAYER_PASSIVE,
  [ST_PLAYER_ACTIVE][EV_ROLL_DICE_REQ] = ST_PLAYER_ACTIVE,
  [ST_PLAYER_ACTIVE][EV_ROLLED_DICE] = ST_PLAYER_PASSIVE,
  [ST_PLAYER_ACTIVE][EV_CONNECTION_LOST] = ST_TEMPORARILY_DISCONNECTED,
  [ST_PLAYER_ACTIVE][EV_GAME_OVER] = ST_LOBBY,
  [ST_PLAYER_ACTIVE][EV_CHANGE_TURN] = ST_PLAYER_PASSIVE,
  [ST_PLAYER_ACTIVE][EV_DISCONNECT_REQ] = ST_DISCONNECTED,
  [ST_PLAYER_PASSIVE][EV_CHANGE_TURN] = ST_PLAYER_PASSIVE,
  [ST_PLAYER_PASSIVE][EV_GAME_OVER] = ST_LOBBY,
  [ST_PLAYER_PASSIVE][EV_CONNECTION_LOST] = ST_TEMPORARILY_DISCONNECTED,
  [ST_PLAYER_PASSIVE][EV_DISCONNECT_REQ] = ST_DISCONNECTED,
  [ST_GAME_OVER][EV_LEAVE_ROOM_REQ] = ST_LOBBY,
  [ST_GAME_OVER][EV_DISCONNECT_REQ] = ST_DISCONNECTED,
  [ST_TEMPORARILY_DISCONNECTED][EV_RECONNECT_REQ] = ST_PLAYER_PASSIVE,
  [ST_TEMPORARILY_DISCONNECTED][EV_TIMEOUT] = ST_DISCONNECTED,
};

const char * const disconnect_str[] = {
    [RECONNECTED] = "RECONNECTED",
    [SHORT_DISCONNECT] = "SHORT_DISCONNECT",
    [LONG_DISCONNECT] = "LONG_DISCONNECT"
};

const char * const log_level_str[] = {
    [LOG_DEBUG] = "DEBUG",
    [LOG_INFO] = "INFO",
    [LOG_WARNING] = "WARNING",
    [LOG_ERROR] = "ERROR"
};

const char * const state_str[] = {
    [ST_NOT_ALLOWED] = "ST_NOT_ALLOWED",
    [ST_CONNECTED] = "ST_CONNECTED",
    [ST_LOBBY] = "ST_LOBBY",
    [ST_WAITING_IN_ROOM] = "ST_WAITING_IN_ROOM",
    [ST_PLAYER_ACTIVE] = "ST_PLAYER_ACTIVE",
    [ST_PLAYER_PASSIVE] = "ST_PLAYER_PASSIVE",
    [ST_GAME_OVER] = "ST_GAME_OVER",
    [ST_TEMPORARILY_DISCONNECTED] = "ST_TEMPORARILY_DISCONNECTED",
    [ST_DISCONNECTED] = "ST_DISCONNECTED"
};

const char * const event_str[] = {
    [EV_CONNECT_REQ] = "EV_CONNECT_REQ",
    [EV_LIST_ROOMS_REQ] = "EV_LIST_ROOMS_REQ",
    [EV_JOIN_ROOM_REQ] = "EV_JOIN_ROOM_REQ",
    [EV_CREATE_ROOM_REQ] = "EV_CREATE_ROOM_REQ",
    [EV_LEAVE_ROOM_REQ] = "EV_LEAVE_ROOM_REQ",
    [EV_START_GAME] = "EV_START_GAME",
    [EV_ROLL_DICE_REQ] = "EV_ROLL_DICE_REQ",
    [EV_CHANGE_TURN] = "EV_CHANGE_TURN",
    [EV_END_TURN_REQ] = "EV_END_TURN_REQ",
    [EV_ROLLED_DICE] = "EV_ROLLED_DICE",
    [EV_RECONNECT_REQ] = "EV_RECONNECT_REQ",
    [EV_GAME_OVER] = "EV_GAME_OVER",
    [EV_DISCONNECT_REQ] = "EV_DISCONNECT_REQ",
    [EV_CONNECTION_LOST] = "EV_CONNECTION_LOST",
    [EV_TIMEOUT] = "EV_TIMEOUT"
};

// Return the resulting state for an event, or ST_NOT_ALLOWED if it is invalid.
int allowed_transition(State state, Event event) {
  return transitions[state][event];
}

// Allocate and initialize a room when its settings are within supported limits.
Room *new_room(int id, int capacity, int score_limit) {
  Room *room;
    if (capacity > 6 || capacity < 2 || score_limit < 50) return NULL;

  room = malloc(sizeof(Room));
  if (!room) {
    return NULL;
  }
  room->capacity = capacity;
  room->score_limit = score_limit;
  room->playing = false;
  memset(room->players, 0, 6 * sizeof(Player *));
  room->player_count = 0;
  room->active_player = -1;
  room->room_id = id;

  printf("New room %d with capacity %d and score limit %d created.\n", room->room_id, room->capacity, room->score_limit);
  return room;
}

// Generate a fixed-length uppercase key for reconnecting a player.
char *generate_session_key() {
  static char key[32];
  for (size_t i = 0; i < sizeof(key) - 1; i++) {
    key[i] = 'A' + (rand() % 26);
  }
  key[sizeof(key) - 1] = '\0';
  return key;
}

// Allocate a player record and initialize its connection and game state.
Player *new_player(int socket, int id) {
  Player *player = calloc(1, sizeof(Player));
  if (player == NULL) {
    return NULL;
  }
  player->socket = socket;
  player->state = ST_CONNECTED;
  snprintf(player->session_key, sizeof(player->session_key), "%s", generate_session_key());
  player->score = 0;
  player->round_score = 0;
  player->cast_score = 0;
  player->id = id;
  player->buffer_length = 0;
  player->room_id = -1;
  player->last_activity = time(NULL);
  player->time_disconnected = 0;
  memset(player->message_buffer, 0, BUFFER_SIZE);
  memset(player->dice, 0, 6 * sizeof(int));
  memset(player->locked_dice, 0, 6 * sizeof(int));
  return player;
}

// Allocate the server's player and room tables.
ServerContext *new_server_context(int max_players, int max_rooms) {
    ServerContext *context = calloc(1, sizeof(ServerContext));
    if (context == NULL) {
        return NULL;
    }
    context->max_players = max_players;
    context->max_rooms = max_rooms;
    context->players = calloc(max_players, sizeof(Player *));
    context->rooms = calloc(max_rooms, sizeof(Room *));
    if (context->players == NULL || context->rooms == NULL) {
        free(context->players);
        free(context->rooms);
        free(context);
        return NULL;
    }
    context->room_count = 1;
    context->player_count = 0;
    context->log_filename = create_new_log_file();
    if (context->log_filename == NULL) {
        free(context->players);
        free(context->rooms);
        free(context);
        return NULL;
    }
    context->log_level = LOG_INFO;
    return context;
}

// Format a protocol message using the command name and optional payload.
char *build_message(MessageType type, const char *payload) {
  static char message[1024];

  if (strlen(payload) == 0) {
    snprintf(message, sizeof(message), "%s\n", command_table[type].command_str);
  } else {
    snprintf(message, sizeof(message), "%s|%s\n", command_table[type].command_str, payload);
  }
  
  return message;
}

// Apply a state transition, disconnecting clients that attempt invalid events.
int process_client_event(ServerContext *ctx, Player *player, Event event) {
    if (player == NULL || (unsigned int)player->state >= STATES_COUNT ||
        (unsigned int)event >= EVENTS_COUNT) {
        log_message(ctx, "Invalid player state or event supplied to state transition.", LOG_ERROR);
        return ERR_INVALID_TRANSITION;
    }

    State previous_state = player->state;
    State next_state = allowed_transition(player->state, event);
    
    if (next_state == ST_NOT_ALLOWED) {
        char log_text[160];
        snprintf(log_text, sizeof(log_text),
                 "Player %d (%s): event %s is invalid in state %s.",
                 player->id, player->username[0] ? player->username : "unregistered",
                 event_str[event], state_str[previous_state]);
        log_message(ctx, log_text, LOG_WARNING);
        printf("ERROR: Invalid transition from state %d with event %d. Disconnecting client.\n",
               player->state, event);
        char payload[256];
        snprintf(payload, sizeof(payload), "%d|Invalid transition", ERR_INVALID_TRANSITION);
        
        handle_error(ctx, player, payload);

        return ERR_INVALID_TRANSITION;
    }
    
    player->state = next_state;
    if (previous_state != next_state) {
        char log_text[160];
        snprintf(log_text, sizeof(log_text),
                 "Player %d (%s) state changed: %s -> %s (%s).",
                 player->id, player->username[0] ? player->username : "unregistered",
                 state_str[previous_state], state_str[next_state], event_str[event]);
        log_message(ctx, log_text, LOG_DEBUG);
    }
    return ERR_NONE;
}

// Release a room and detach its players without freeing their player records.
void destroy_room(ServerContext *ctx, int room_id) {
    if (ctx == NULL || room_id <= 0 || room_id > ctx->max_rooms) return;

    if (ctx->rooms[room_id - 1] != NULL) {
        char log_text[80];
        snprintf(log_text, sizeof(log_text), "Destroying room %d.", room_id);
        log_message(ctx, log_text, LOG_INFO);
        printf("Destroying room ID: %d\n", room_id);
        fflush(stdout);
        
        // Detach players from the room without freeing their player records.
        for (int i = 0; i < ctx->rooms[room_id - 1]->capacity; i++) {
            if (ctx->rooms[room_id - 1]->players[i] != NULL) (ctx->rooms[room_id - 1]->players[i])->room_id = 0;
            ctx->rooms[room_id - 1]->players[i] = NULL;
        }
        
        free(ctx->rooms[room_id - 1]);
        ctx->rooms[room_id - 1] = NULL; // Make this room slot available for reuse.
        
        if (ctx->room_count > 0) {
            ctx->room_count--;
        }

        printf("[DEBUG] Room ID %d destroyed successfully.\n", room_id);
        fflush(stdout);
    }
}

// Detach and free a player, removing it from its room and the player table.
void remove_player_from_context(ServerContext *ctx, Player *player) {
    if (ctx == NULL || player == NULL) return;

    char log_text[96];
    snprintf(log_text, sizeof(log_text), "Releasing player %d from the server context.", player->id);
    log_message(ctx, log_text, LOG_DEBUG);

    printf("Removing player %s (ID: %d, socket: %d)\n", 
           player->username[0] ? player->username : "Unregistered", 
           player->id, player->socket);
    fflush(stdout);

    // If the player is a member of a room, remove them from it.
    if (player->room_id > 0 && player->room_id <= ctx->max_rooms) {
        Room *room = ctx->rooms[player->room_id - 1];
        if (room != NULL) {
            for (int i = 0; i < room->capacity; i++) {
                Player *play = room->players[i];

                if (play == player) {
                    room->players[i] = NULL;
                    room->player_count--;
                    player->room_id = 0;
                    break;
                }
            }

            if (room->player_count == 0) {
                destroy_room(ctx, room->room_id);
            }
        } else {
            player->room_id = 0;
        }
    }

    if (player->socket > 0) {
        close(player->socket);
        player->socket = -1;
    }

    int removed_id = player->id;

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

    printf("[DEBUG] Player ID: %d successfully cleaned up.\n", removed_id);
    fflush(stdout);
}

// Release every room, player, and allocation owned by the server context.
void free_context(ServerContext **context) {
    if (context == NULL || *context == NULL) return; // Nothing to release.

    printf("[DEBUG] Initiating full context cleanup...\n");
    fflush(stdout);

    // Destroy each allocated room before freeing the room table.
    for (int i = 0; i < (*context)->max_rooms; i++) {
        if ((*context)->rooms[i]) {
            destroy_room(*context, (*context)->rooms[i]->room_id);
        }
    }

    // Remove each allocated player before freeing the player table.
    for (int i = 0; i < (*context)->max_players; i++) {
        if ((*context)->players[i]) {
            remove_player_from_context(*context, (*context)->players[i]);
        }
    }

    free((*context)->rooms); // Release the dynamically allocated tables.
    free((*context)->players);
    free((*context)->log_filename);
    free(*context);
    *context = NULL;

    printf("[DEBUG] Full context cleanup completed.\n");
    fflush(stdout);
}