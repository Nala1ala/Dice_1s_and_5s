#ifndef HELPER_FUNCS_H
#define HELPER_FUNCS_H

#include "server_structs.h"

/* Broadcasts a complete protocol frame to connected players in a room. */
void broadcast_to_room(ServerContext *ctx, int room_id, const char *message);
/* Starts play, chooses the first turn, and synchronizes the room. */
int game_start(ServerContext *ctx, Room *room);
/* Finds an available room seat, or removes stale disconnected occupants. */
int find_empty_slot_in_room(ServerContext *ctx, Room *room);
/* Reports whether a roll has no triple or one/five scoring combination. */
bool is_busted(int counts[7]);
/* Calculates Farkle score, mutating the counts for dice consumed by the score. */
int current_score(int counts[7], bool *hot_dice);
/* Broadcasts final standings, resets players, and destroys the finished room. */
int game_over(ServerContext *ctx, Room *room, int winner);
/* Advances to the next eligible player and broadcasts the turn and scores. */
int change_turn(ServerContext *ctx, Room *room, int current_player);
/* Preserves an in-game player for temporary reconnection. */
void handle_short_disconnect(ServerContext *ctx, Player *p);
/* Permanently removes a player and updates or ends their room as needed. */
void handle_long_disconnect(ServerContext *ctx, Player *p);
/* Sends an error, logs it, and transitions the player to permanent disconnect. */
int handle_error(ServerContext *ctx, Player *player, char *error_msg);

#endif
