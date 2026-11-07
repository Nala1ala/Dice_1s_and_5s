#ifndef SERVER_STRUCTS_H
#define SERVER_STRUCTS_H

#include <stdbool.h>
#include <stdlib.h>
#include "handlers.h"

#define BUFFER_SIZE 1024

typedef enum e_state {
    ST_NOT_ALLOWED = 0,
    ST_CONNECTED,
    ST_LOBBY,
    ST_WAITING_IN_ROOM,
    ST_PLAYER_ACTIVE,
    ST_PLAYER_PASSIVE,
    ST_GAME_OVER,
    ST_TEMPORARILY_DISCONNECTED,
    ST_DISCONNECTED,
    STATES_COUNT
} State;

typedef enum e_event {
  EV_CONNECT_REQ = 0,
  EV_LIST_ROOMS_REQ,
  EV_JOIN_ROOM_REQ,
  EV_CREATE_ROOM_REQ,
  EV_LEAVE_ROOM_REQ,
  EV_START_GAME,
  EV_ROLL_DICE_REQ,
  EV_CHANGE_TURN,
  EV_END_TURN_REQ,
  EV_ROLLED_DICE,
  EV_RECONNECT_REQ,
  EV_GAME_OVER,
  EV_DISCONNECT_REQ,
  EV_CONNECTION_LOST,
  EV_TIMEOUT,
  EVENTS_COUNT
} Event;

typedef enum e_error {
  ERR_NONE = 0,
  ERR_INVALID_TRANSITION,
  ERR_INVALID_MESSAGE,
  ERR_ROOM_FULL,
  ERR_ROOM_NOT_FOUND,
  ERR_PLAYER_NOT_FOUND,
  ERR_GAME_ALREADY_STARTED,
  ERR_GAME_NOT_STARTED,
  ERR_INVALID_SCORE_LIMIT,
  ERR_ROOM_LIMIT_REACHED,
  ERR_PLAYER_LIMIT_REACHED
} Error;

typedef enum e_message_type {
  MSG_CONNECT_REQ = 0,
  MSG_CONNECT_OK,
  MSG_LIST_ROOMS_REQ,
  MSG_LIST_ROOMS_RESP,
  MSG_JOIN_ROOM_REQ,
  MSG_JOIN_ROOM_OK,
  MSG_CREATE_ROOM_REQ,
  MSG_CREATE_ROOM_OK,
  MSG_LEAVE_ROOM_REQ,
  MSG_LEAVE_ROOM_OK,
  MSG_START_GAME,
  MSG_ROLL_DICE_REQ,
  MSG_CHANGE_TURN,
  MSG_END_TURN_REQ,
  MSG_END_TURN_OK,
  MSG_ROLLED_DICE,
  MSG_RECONNECT_REQ,
  MSG_RECONNECT_OK,
  MSG_GAME_OVER,
  MSG_DISCONNECT_REQ,
  MSG_DISCONNECT_OK,
  MSG_ERROR,
  MSG_PING,
  MSG_PONG,
  MESSAGE_TYPES_COUNT
} MessageType;

const char * const state_str[] = {
    [ST_NOT_ALLOWED] = "not allowed",
    [ST_CONNECTED] = "connected",
    [ST_WAITING_IN_ROOM] = "waiting in room",
    [ST_LOBBY]  = "lobby",
    [ST_PLAYER_ACTIVE]  = "player active",
    [ST_PLAYER_PASSIVE] = "player passive",
    [ST_GAME_OVER] = "game over",
    [ST_TEMPORARILY_DISCONNECTED] = "temporarily disconnected",
    [ST_DISCONNECTED] = "disconnected"
};

const char * const event_str[] = {
    [EV_CONNECT_REQ] = "connect request",
    [EV_LIST_ROOMS_REQ] = "list rooms request",
    [EV_JOIN_ROOM_REQ] = "join room request",
    [EV_CREATE_ROOM_REQ] = "create room request",
    [EV_LEAVE_ROOM_REQ] = "leave room request",
    [EV_START_GAME] = "start game",
    [EV_ROLL_DICE_REQ] = "roll dice request",
    [EV_CHANGE_TURN] = "change turn",
    [EV_END_TURN_REQ] = "end turn request",
    [EV_ROLLED_DICE] = "rolled dice",
    [EV_RECONNECT_REQ] = "reconnect request",
    [EV_GAME_OVER] = "game over",
    [EV_DISCONNECT_REQ] = "disconnect request",
    [EV_CONNECTION_LOST] = "connection lost",
    [EV_TIMEOUT] = "timeout"
};

State transitions[STATES_COUNT][EVENTS_COUNT] = {
  [ST_CONNECTED][EV_CONNECT_REQ] = ST_LOBBY,
  [ST_LOBBY][EV_LIST_ROOMS_REQ] = ST_LOBBY,
  [ST_LOBBY][EV_JOIN_ROOM_REQ] = ST_WAITING_IN_ROOM,
  [ST_LOBBY][EV_CREATE_ROOM_REQ] = ST_WAITING_IN_ROOM,
  [ST_LOBBY][EV_DISCONNECT_REQ] = ST_DISCONNECTED,
  [ST_WAITING_IN_ROOM][EV_START_GAME] = ST_PLAYER_ACTIVE,
  [ST_WAITING_IN_ROOM][EV_START_GAME] = ST_PLAYER_PASSIVE,
  [ST_WAITING_IN_ROOM][EV_LEAVE_ROOM_REQ] = ST_LOBBY,
  [ST_PLAYER_ACTIVE][EV_END_TURN_REQ] = ST_PLAYER_PASSIVE,
  [ST_PLAYER_ACTIVE][EV_ROLL_DICE_REQ] = ST_PLAYER_ACTIVE,
  [ST_PLAYER_ACTIVE][EV_ROLLED_DICE] = ST_PLAYER_PASSIVE,
  [ST_PLAYER_ACTIVE][EV_CONNECTION_LOST] = ST_TEMPORARILY_DISCONNECTED,
  [ST_PLAYER_ACTIVE][EV_GAME_OVER] = ST_GAME_OVER,
  [ST_PLAYER_PASSIVE][EV_CHANGE_TURN] = ST_PLAYER_ACTIVE,
  [ST_PLAYER_PASSIVE][EV_GAME_OVER] = ST_GAME_OVER,
  [ST_PLAYER_PASSIVE][EV_CONNECTION_LOST] = ST_TEMPORARILY_DISCONNECTED,
  [ST_GAME_OVER][EV_LEAVE_ROOM_REQ] = ST_LOBBY,
  [ST_TEMPORARILY_DISCONNECTED][EV_RECONNECT_REQ] = ST_PLAYER_PASSIVE,
  [ST_TEMPORARILY_DISCONNECTED][EV_RECONNECT_REQ] = ST_PLAYER_ACTIVE,
  [ST_TEMPORARILY_DISCONNECTED][EV_TIMEOUT] = ST_DISCONNECTED,
};

typedef struct {
  int socket;
  int id;
  State state;
  char session_key[32] = {0};
  char username[32] = {0};
  int score = 0;
  int round_score = 0;
  int cast_score = 0;
  char message_buffer[BUFFER_SIZE];
  int buffer_length;
  int room_id;
  int dice[6] = {0};
  int locked_dice[6] = {0};
} Player;

typedef struct {
  int room_id;
  bool playing;
  int capacity;
  int score_limit;
  Player players[6];
  int player_count = 0;
} Room;

typedef struct {
    int max_players;       
    int max_rooms;         
    Player *players;       
    Room *rooms;
    player_count = 0;
    room_count = 1;       
} ServerContext;

typedef int (*MessageHandler)(ServerContext *ctx, Player *player, const char *payload);

typedef struct {
    const char *command_str;      // message Header (command)
    bool requires_payload;        // payload optionality
    MessageHandler handler_func;  // pointer to handler function
} CommandDefinition;

CommandDefinition command_table[] = {
    [MSG_CONNECT_REQ] = { "CONNECT_REQ", true, handle_connect_req },
    [MSG_CONNECT_OK] = { "CONNECT_OK", false, NULL },
    [MSG_LIST_ROOMS_REQ] = { "LIST_ROOMS_REQ", false, handle_list_rooms_req },
    [MSG_LIST_ROOMS_RESP] = { "LIST_ROOMS_RESP", false, NULL },
    [MSG_JOIN_ROOM_REQ] = { "JOIN_ROOM_REQ", true, handle_join_room_req },
    [MSG_JOIN_ROOM_OK] = { "JOIN_ROOM_OK", false, NULL },
    [MSG_CREATE_ROOM_REQ] = { "CREATE_ROOM_REQ", true, handle_create_room_req },
    [MSG_CREATE_ROOM_OK] = { "CREATE_ROOM_OK", false, NULL },
    [MSG_LEAVE_ROOM_REQ] = { "LEAVE_ROOM_REQ", false, handle_leave_room_req },
    [MSG_LEAVE_ROOM_OK] = { "LEAVE_ROOM_OK", false, NULL },
    [MSG_START_GAME] = { "START_GAME", false, NULL },
    [MSG_ROLL_DICE_REQ] = { "ROLL_DICE_REQ", true, handle_roll_dice_req },
    [MSG_ROLL_DICE_RESP] = { "ROLL_DICE_RESP", false, NULL },
    [MSG_CHANGE_TURN] = { "CHANGE_TURN", false, NULL },
    [MSG_END_TURN_REQ] = { "END_TURN_REQ", true, handle_end_turn_req },
    [MSG_END_TURN_OK] = { "END_TURN_OK", false, NULL },
    [MSG_ROLLED_DICE] = { "ROLLED_DICE", false, NULL },
    [MSG_RECONNECT_REQ] = { "RECONNECT_REQ", true, handle_reconnect_req },
    [MSG_RECONNECT_OK] = { "RECONNECT_OK", false, NULL },
    [MSG_GAME_OVER] = { "GAME_OVER", false, NULL },
    [MSG_DISCONNECT_REQ] = { "DISCONNECT_REQ", true, handle_disconnect_req },
    [MSG_DISCONNECT_OK] = { "DISCONNECT_OK", false, NULL }
};

int process_client_event(Player *player, Event event);
char *build_message(MessageType type, const char *payload);
Room *new_room(int capacity, int score_limit);

#endif