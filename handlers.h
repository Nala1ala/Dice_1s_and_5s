#ifndef HANDLERS_H
#define HANDLERS_H

#include "server_structs.h"

/* Protocol request handlers; each returns ERR_NONE or the specific validation/error code. */
int handle_connect_req(ServerContext *ctx, Player *player, const char *payload);
int handle_disconnect_req(ServerContext *ctx, Player *player, const char *payload);
int handle_create_room_req(ServerContext *ctx, Player *player, const char *payload);
int handle_join_room_req(ServerContext *ctx, Player *player, const char *payload);
int handle_leave_room_req(ServerContext *ctx, Player *player, const char *payload);
int handle_list_rooms_req(ServerContext *ctx, Player *player, const char *payload);
int handle_roll_dice_req(ServerContext *ctx, Player *player, const char *payload);
int handle_end_turn_req(ServerContext *ctx, Player *player, const char *payload);
int handle_reconnect_req(ServerContext *ctx, Player *player, const char *payload);
int handle_ping_req(ServerContext *ctx, Player *player, const char *payload);

#endif