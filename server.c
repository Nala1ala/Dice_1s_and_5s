#include <stdio.h>
#include <stdlib.h>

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
  char session_key[32];
  char username[32];
  int score;
} Player;

typedef struct {
  int room_id;
  int playing;
  int capacity;
  int score_limit;
  Player players[6];
} Room;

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
  return room;
}

int main() {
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