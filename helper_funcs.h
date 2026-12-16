#ifndef HELPER_FUNCS_H
#define HELPER_FUNCS_H

#include "server_structs.h"

void broadcast_to_room(ServerContext *ctx, int room_id, const char *message);
int game_start(ServerContext *ctx, Room *room);
int find_empty_slot_in_room(ServerContext *ctx, Room *room);
bool is_busted(int counts[7]);
int current_score(int counts[7], bool *hot_dice);
int game_over(ServerContext *ctx, Room *room, int winner);
int change_turn(ServerContext *ctx, Room *room, int current_player);
void handle_short_disconnect(ServerContext *ctx, Player *p);
void handle_long_disconnect(ServerContext *ctx, Player *p);
int handle_error(ServerContext *ctx, Player *player, char *error_msg);

#endif
