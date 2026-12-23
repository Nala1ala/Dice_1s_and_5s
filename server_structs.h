#ifndef SERVER_STRUCTS_H
#define SERVER_STRUCTS_H

#include <stdbool.h>
#include <time.h>

#define BUFFER_SIZE 1024

/* Connection and game states used by the server's transition table. */
typedef enum e_state {
    ST_NOT_ALLOWED = 0, /* Sentinel for an invalid state/event pair. */
    ST_CONNECTED,
    ST_LOBBY,
    ST_WAITING_IN_ROOM,
    ST_PLAYER_ACTIVE,
    ST_PLAYER_PASSIVE,
    ST_GAME_OVER,
    ST_TEMPORARILY_DISCONNECTED,
    ST_DISCONNECTED,
    STATES_COUNT /* Number of defined states; used to size the transition table. */
} State;

/* Status values broadcast when a player disconnects or reconnects. */
typedef enum e_disconnect {
  RECONNECTED = 0,
  SHORT_DISCONNECT,
  LONG_DISCONNECT
} Disconnect;

extern const char * const disconnect_str[];

/* Events that may change a player's connection or game state. */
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

/* Error codes returned by message handlers and state-transition helpers. */
typedef enum e_error {
  ERR_NONE = 0,
  ERR_INVALID_TRANSITION,
  ERR_INVALID_MESSAGE,
  ERR_ROOM_FULL,
  ERR_ROOM_NOT_FOUND,
  ERR_PLAYER_NOT_FOUND,
  ERR_ROOM_LIMIT_REACHED,
  ERR_PLAYER_LIMIT_REACHED
} Error;

/* Commands supported by the text-based client/server protocol. */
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
  /* MSG_END_TURN_OK, */
  MSG_ROLLED_DICE,
  MSG_RECONNECT_REQ,
  MSG_RECONNECT_OK,
  MSG_GAME_OVER,
  MSG_DISCONNECT_REQ,
  MSG_DISCONNECT_OK,
  MSG_ERROR,
  MSG_PING,
  MSG_PONG,
  MSG_PLAYER_STATUS,
  MESSAGE_TYPES_COUNT
} MessageType;

typedef enum e_log_level {
  LOG_DEBUG = 0,
  LOG_INFO,
  LOG_WARNING,
  LOG_ERROR,
  LOG_LEVELS_COUNT
} LogLevel;

extern const char * const log_level_str[];

extern State transitions[STATES_COUNT][EVENTS_COUNT];

/* Per-client connection, identity, game, and receive-buffer state. */
typedef struct {
  int socket; /* -1 when no client socket is attached. */
  int id; /* Stable player slot used as the player ID. */
  State state;
  char session_key[32]; /* Credential used to authenticate reconnection. */
  char username[32];
  int score;
  int round_score;
  int cast_score;
  char message_buffer[BUFFER_SIZE];
  int buffer_length;
  int room_id; /* Zero for the lobby; positive IDs identify rooms. */
  int dice[6];
  int locked_dice[6];
  time_t last_activity;
  time_t time_disconnected;
} Player;

/* Game settings and player seats for one room. */
typedef struct {
  int room_id;
  bool playing;
  int capacity;
  int score_limit;
  Player *players[6]; /* Fixed-size seat array; unused seats are NULL. */
  int player_count;
  int active_player;
} Room;

/* Owns the server's player and room tables and their configured limits. */
typedef struct {
    int max_players;       
    int max_rooms;         
    Player **players;       
    Room **rooms;
    int player_count;
    int room_count;
    char *log_filename; /* Path to the log file created at server startup. */
    LogLevel log_level; /* Current logging level; messages below this level are ignored. */
} ServerContext;

typedef int (*MessageHandler)(ServerContext *ctx, Player *player, const char *payload);

/* Metadata and callback associated with one protocol command. */
typedef struct {
    const char *command_str;      // Protocol command name.
    bool requires_payload;        // Whether requests of this type need a payload.
    MessageHandler handler_func;  // Request handler, or NULL for server-only messages.
} CommandDefinition;

extern CommandDefinition command_table[];

/* Finds the next state for a state/event pair, or ST_NOT_ALLOWED. */
int allowed_transition(State state, Event event);
/* Applies a state event and rejects invalid state transitions. */
int process_client_event(ServerContext *ctx, Player *player, Event event);
/* Formats a newline-terminated protocol frame in a reusable static buffer. */
char *build_message(MessageType type, const char *payload);
/* Validates and allocates an initialized room. */
Room *new_room(int id, int capacity, int score_limit);
/* Allocates and initializes a connected player slot. */
Player *new_player(int socket, int id);
/* Allocates the server context and its player and room tables. */
ServerContext *new_server_context(int max_players, int max_rooms);
/* Detaches room occupants and releases the room allocation. */
void destroy_room(ServerContext *ctx, int room_id);
/* Removes a player from rooms and from the server context. */
void remove_player_from_context(ServerContext *ctx, Player *player);
/* Releases all rooms, players, log state, and context allocations. */
void free_context(ServerContext **context);

#endif