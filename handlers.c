/*
 * Protocol request handlers:
 * validates client requests and applies room, turn, and reconnection operations.
 */

#include "handlers.h"
#include "helper_funcs.h"
#include "logger.h"

#include <sys/socket.h> 
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <ctype.h>  // isalnum
#include <errno.h>

CommandDefinition command_table[] = {
    [MSG_CONNECT_REQ] = { "CONNECT_REQ", true, handle_connect_req },
    [MSG_CONNECT_OK] = { "CONNECT_OK", true, NULL },
    [MSG_LIST_ROOMS_REQ] = { "LIST_ROOMS_REQ", false, handle_list_rooms_req },
    [MSG_LIST_ROOMS_RESP] = { "LIST_ROOMS_RESP", true, NULL },
    [MSG_JOIN_ROOM_REQ] = { "JOIN_ROOM_REQ", true, handle_join_room_req },
    [MSG_JOIN_ROOM_OK] = { "JOIN_ROOM_OK", false, NULL },
    [MSG_CREATE_ROOM_REQ] = { "CREATE_ROOM_REQ", true, handle_create_room_req },
    [MSG_CREATE_ROOM_OK] = { "CREATE_ROOM_OK", false, NULL },
    [MSG_LEAVE_ROOM_REQ] = { "LEAVE_ROOM_REQ", false, handle_leave_room_req },
    [MSG_LEAVE_ROOM_OK] = { "LEAVE_ROOM_OK", false, NULL },
    [MSG_START_GAME] = { "START_GAME", true, NULL },
    [MSG_ROLL_DICE_REQ] = { "ROLL_DICE_REQ", true, handle_roll_dice_req },
    [MSG_CHANGE_TURN] = { "CHANGE_TURN", true, NULL },
    [MSG_END_TURN_REQ] = { "END_TURN_REQ", true, handle_end_turn_req },
    /* [MSG_END_TURN_OK] = { "END_TURN_OK", false, NULL },*/
    [MSG_ROLLED_DICE] = { "ROLLED_DICE", true, NULL },
    [MSG_RECONNECT_REQ] = { "RECONNECT_REQ", true, handle_reconnect_req },
    [MSG_RECONNECT_OK] = { "RECONNECT_OK", true, NULL },
    [MSG_GAME_OVER] = { "GAME_OVER", true, NULL },
    [MSG_DISCONNECT_REQ] = { "DISCONNECT_REQ", false, handle_disconnect_req },
    [MSG_DISCONNECT_OK] = { "DISCONNECT_OK", false, NULL },
    [MSG_ERROR] = { "ERROR", true, NULL },
    [MSG_PING] = { "PING", false, handle_ping_req },
    [MSG_PONG] = { "PONG", false, NULL },
    [MSG_PLAYER_STATUS] = { "PLAYER_STATUS", true, NULL }
};

// Validate and store the requested username before completing the handshake.
int handle_connect_req(ServerContext *ctx, Player *player, const char *payload) {
    char *delimiter = strchr(payload, '|');
    char pl[256];
    char *msg;

    if (delimiter) {
        snprintf(pl, sizeof(pl), "%d|Invalid payload", ERR_INVALID_MESSAGE);
        handle_error(ctx, player, pl);
        return ERR_INVALID_MESSAGE;
    }

    for (size_t i = 0; i < strlen(payload); i++) {
        if (!isalnum(payload[i])) {
            snprintf(pl, sizeof(pl), "%d|Invalid username", ERR_INVALID_MESSAGE);
            handle_error(ctx, player, pl);
            return ERR_INVALID_MESSAGE;
        }
    }

    size_t name_length = strlen(payload);
    name_length = (name_length > sizeof(player->username) - 1) ? sizeof(player->username) - 1 : name_length;
    memset(player->username, 0, sizeof(player->username));
    strncpy(player->username, payload, name_length);
    player->username[name_length] = '\0';

    int err = process_client_event(ctx, player, EV_CONNECT_REQ);
    if (err == ERR_NONE) {
        snprintf(pl, sizeof(pl), "%d|%s", player->id, player->session_key);
        msg = build_message(MSG_CONNECT_OK, pl);
        send(player->socket, msg, strlen(msg), 0);

        return ERR_NONE;
    }

    return err;
}

// Apply the state transition before closing the client's socket.
int handle_disconnect_req(ServerContext *ctx, Player *player, const char *payload) {
    if (process_client_event(ctx, player, EV_DISCONNECT_REQ) != ERR_NONE) {
        return ERR_INVALID_TRANSITION;
    }
    payload = payload;

    if (player->socket > 0) {
       char *msg = build_message(MSG_DISCONNECT_OK, "");
        send(player->socket, msg, strlen(msg), 0); 
    }
    
    handle_long_disconnect(ctx, player);
    return ERR_NONE;
}

// Parse the requested room settings, allocate a room, and seat its creator.
int handle_create_room_req(ServerContext *ctx, Player *player, const char *payload) {
    char *msg;

    // Reject requests once the configured room limit has been reached.
    if (ctx->room_count - 1 >= ctx->max_rooms) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Room limit reached", ERR_ROOM_LIMIT_REACHED);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_ROOM_LIMIT_REACHED;
    }

    int capacity, score_limit;
    char *end;
    char *delimiter = strchr(payload, '|');
    // The payload contains the room capacity and score limit, separated by '|'.
    if (!delimiter) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Invalid payload", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_INVALID_MESSAGE;
    }

    char num_str[32];
    size_t num_length = delimiter - payload;
    num_length = (num_length > sizeof(num_str) - 1) ? sizeof(num_str) - 1 : num_length;
    strncpy(num_str, payload, num_length);
    num_str[num_length] = '\0';

    capacity = strtol(num_str, &end, 10);
    if (*end != '\0' || capacity < 2 || capacity > 6) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Invalid capacity", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_INVALID_MESSAGE;
    }

    score_limit = strtol(delimiter + 1, &end, 10);
    if (*end != '\0' || score_limit <= 0) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Invalid score limit", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_INVALID_MESSAGE;
    }

    // Reserve the first unused room slot and convert its index to a room ID.
    int room_id = -1;
    for (int i = 0; i < ctx->max_rooms; i++) {
        if (ctx->rooms[i] == NULL) {
            room_id = i + 1; // Room IDs start at 1; array indices start at 0.
            ctx->room_count++;
            break;
        }
    }

    if (room_id < 1) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Failed to create room", ERR_ROOM_NOT_FOUND);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_ROOM_NOT_FOUND;
    }

    Room *created_room = new_room(room_id, capacity, score_limit);
    if (!created_room) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Failed to create room", ERR_ROOM_NOT_FOUND);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_ROOM_NOT_FOUND;
    }

    ctx->rooms[room_id - 1] = created_room;

    // Move the creator into the room only after the state transition succeeds.
    int err = process_client_event(ctx, player, EV_CREATE_ROOM_REQ);

    if (err == ERR_NONE) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d", created_room->room_id);
        msg = build_message(MSG_CREATE_ROOM_OK, pl);
        send(player->socket, msg, strlen(msg), 0);

        created_room->players[0] = player;
        created_room->player_count++;
        player->room_id = created_room->room_id;
        char log_text[128];
        snprintf(log_text, sizeof(log_text), "Player %d created room %d (capacity %d, score limit %d).",
                 player->id, created_room->room_id, created_room->capacity, created_room->score_limit);
        log_message(ctx, log_text, LOG_INFO);

        return ERR_NONE;
    }

    return err;
}

// Validate the room ID, add the player, and start a full room.
int handle_join_room_req(ServerContext *ctx, Player *player, const char *payload) {
    if (player->state != ST_LOBBY) {
        return process_client_event(ctx, player, EV_JOIN_ROOM_REQ);
    }

    if (payload[0] == '\0' || isspace((unsigned char)payload[0]) || payload[0] == '+') {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Invalid room ID", ERR_INVALID_MESSAGE);
        char *msg = build_message(MSG_ERROR, pl);
        if (msg) send(player->socket, msg, strlen(msg), 0);
        return ERR_INVALID_MESSAGE;
    }

    long parsed_id;
    char *end;
    parsed_id = strtol(payload, &end, 10);
    char *msg;
    
    if (errno == ERANGE || end == payload || *end != '\0') {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Invalid room ID", ERR_INVALID_MESSAGE);
        char *msg = build_message(MSG_ERROR, pl);
        if (msg) send(player->socket, msg, strlen(msg), 0);
        return ERR_INVALID_MESSAGE;
    }

    if (parsed_id <= 0 || parsed_id > ctx->max_rooms) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Invalid room number", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_INVALID_MESSAGE;
    }

    int room_id = (int)parsed_id;
    Room *room = ctx->rooms[room_id - 1];

    if (!room) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Room not found", ERR_ROOM_NOT_FOUND);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_ROOM_NOT_FOUND;
    }

    int idx_in_room = find_empty_slot_in_room(ctx, room);

    if (idx_in_room == -1) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Room is full", ERR_ROOM_FULL);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_ROOM_FULL;
    }

    // Claim the seat before changing the player's state and notifying them.
    int prev_room_id = player->room_id;
    room->players[idx_in_room] = player;
    room->player_count++;

    player->room_id = room_id;

    int err = process_client_event(ctx, player, EV_JOIN_ROOM_REQ);
    if (err == ERR_NONE) {
        msg = build_message(MSG_JOIN_ROOM_OK, "");
        send(player->socket, msg, strlen(msg), 0);
        char log_text[96];
        snprintf(log_text, sizeof(log_text), "Player %d joined room %d.",
                 player->id, room->room_id);
        log_message(ctx, log_text, LOG_INFO);

        // A room begins play as soon as its final seat is occupied.
        if (room->player_count == room->capacity) {
            err = game_start(ctx, room);

            if (err != ERR_NONE) return err;
        }
        
        return ERR_NONE;
    }

    room->players[idx_in_room] = NULL;
    room->player_count--;
    player->room_id = prev_room_id;
    return err;
}

// Remove the player from their room and destroy it if it becomes empty.
int handle_leave_room_req(ServerContext *ctx, Player *player, const char *payload) {
    payload = payload;
    int err = process_client_event(ctx, player, EV_LEAVE_ROOM_REQ);
    if (err != ERR_NONE) return err;

    // Locate the player's room, then remove their seat and any stale players.
    if (player->room_id > 0 && player->room_id <= ctx->max_rooms)
    {
        Room *room = ctx->rooms[player->room_id - 1];

        if (room != NULL) {
            for (int i = 0; i < room->capacity; i++) {
                Player *play = room->players[i];

                if (play && play->id == player->id) {
                    room->players[i] = NULL;
                    room->player_count--;
                    player->room_id = 0;
                }

                if (play && play->state == ST_DISCONNECTED) {
                    remove_player_from_context(ctx, play);
                    if (ctx->rooms[player->room_id - 1] == NULL) break;
                }
            }

            // Release the room when no players remain.
            if (room->room_id != 0 && ctx->rooms[room->room_id - 1] != NULL && ctx->rooms[room->room_id - 1]->player_count == 0) {
                destroy_room(ctx, room->room_id);
            }

            char *msg = build_message(MSG_LEAVE_ROOM_OK, "");
            send(player->socket, msg, strlen(msg), 0);

            return ERR_NONE;
        }
    }

    char pl[256];
    snprintf(pl, sizeof(pl), "%d|Failed to find room", ERR_ROOM_NOT_FOUND);
    char *msg = build_message(MSG_ERROR, pl);

    send(player->socket, msg, strlen(msg), 0);
    return ERR_ROOM_NOT_FOUND;
}

// Return a delimiter-separated description of every existing room.
int handle_list_rooms_req(ServerContext *ctx, Player *player, const char *payload) {
    payload = payload;
    int err = process_client_event(ctx, player, EV_LIST_ROOMS_REQ);
    if (err != ERR_NONE) return err;

    char pl[4096] = {0};
    int last_byte = 0;
    // Serialize each existing room as a delimiter-separated record.
    for (int i = 0; i < ctx->max_rooms; i++) {
        Room *room = ctx->rooms[i];

        if (room != NULL) {
            last_byte += snprintf(pl + last_byte, sizeof(pl) - last_byte, "%d:%d:%d:%d:%s,", room->room_id, room->capacity, room->score_limit, room->player_count, (room->playing) ? "TRUE" : "FALSE");
        }
    }

    if (last_byte > 0) pl[last_byte - 1] = '\0';

    char *msg = build_message(MSG_LIST_ROOMS_RESP, pl);
    send(player->socket, msg, strlen(msg), 0);
    
    return ERR_NONE;
}

// Validate the dice mask, score newly locked dice, then roll the rest.
int handle_roll_dice_req(ServerContext *ctx, Player *player, const char *payload) {
    char pl[256];
    char *msg;
    
    if (strlen(payload) != 6) {
        snprintf(pl, sizeof(pl), "%d|Invalid dice mask", ERR_INVALID_MESSAGE);
        handle_error(ctx, player, pl);

        return ERR_INVALID_MESSAGE;
    }

    int err = process_client_event(ctx, player, EV_ROLL_DICE_REQ);
    if (err != ERR_NONE) {
        return ERR_INVALID_TRANSITION;
    }

    // Record newly selected dice by value and remember which dice to reroll.
    int counts[7] = {0}; // Index zero is unused; indices 1-6 represent die values.
    int dice_to_throw[6] = {0};
    int dice_to_throw_count = 0;
    bool newly_locked = false;
    bool all_cast = true;

    for (int i = 0; i < 6; i++) {
        if (payload[i] != '0' && payload[i] != '1') {
            snprintf(pl, sizeof(pl), "%d|Invalid dice mask", ERR_INVALID_MESSAGE);
            handle_error(ctx, player, pl);
            return ERR_INVALID_MESSAGE;
        }

        if (player->locked_dice[i] == 1 && payload[i] == '0') {
            snprintf(pl, sizeof(pl), "%d|Cannot unlock locked dice", ERR_INVALID_MESSAGE);
            handle_error(ctx, player, pl);
            return ERR_INVALID_MESSAGE;
        }

        if (payload[i] == '0') {
            dice_to_throw[i] = 1;
            dice_to_throw_count++;
        }

        if (payload[i] == '1' && player->locked_dice[i] == 0) {
            player->locked_dice[i] = 1; // Lock the die
            counts[player->dice[i]]++;
            newly_locked = true;
        }

        if (player->dice[i] == 0) {
            all_cast = false;
        }
    }

    if (all_cast && !newly_locked) {
        snprintf(pl, sizeof(pl), "%d|Must lock at least one die", ERR_INVALID_MESSAGE);
        handle_error(ctx, player, pl);
        return ERR_INVALID_MESSAGE;
    }

    if (!all_cast && newly_locked) {
        snprintf(pl, sizeof(pl), "%d|Cannot lock uncast dice", ERR_INVALID_MESSAGE);
        handle_error(ctx, player, pl);
        return ERR_INVALID_MESSAGE;
    }

    // Selecting every die triggers a hot-dice roll and unlocks all six dice.
    if (dice_to_throw_count == 0) {
        dice_to_throw_count = 6;

        // Roll only the dice marked by the client's mask.
        for (int i = 0; i < 6; i++) {
            player->locked_dice[i] = 0;
            dice_to_throw[i] = 1;
        }
    }

    bool hot_dice = false;
    bool busted = false;
    // Add points from newly locked dice before generating the next roll.
    int score = current_score(counts, &hot_dice);
    player->round_score += score;

    if (!hot_dice) {
        snprintf(pl, sizeof(pl), "%d|Can lock only scoring dice", ERR_INVALID_MESSAGE);
        handle_error(ctx, player, pl);
        return ERR_INVALID_MESSAGE;
    }

    hot_dice = false;
    player->cast_score = 0;
    for (int i = 1; i < 7; i++) {
        counts[i] = 0;
    }

    for (int i = 0; i < 6; i++) {
        if (dice_to_throw[i] == 1) {
            int die_value = (rand() % 6) + 1; // Generate a die value from 1 through 6.
            player->dice[i] = die_value;
            counts[die_value]++;
        }
    }

    // A bust loses the unbanked turn score; otherwise, preview the new roll.
    busted = is_busted(counts);

    if (busted) {
        player->round_score = 0;
        player->cast_score = 0;

        for (int i = 0; i < 6; i++) {
            player->locked_dice[i] = 0;
        }
    } else {
        score = current_score(counts, &hot_dice);
        player->cast_score += score;
    }

    char rolled_values[32] = {0};
    snprintf(rolled_values, sizeof(rolled_values), "%d,%d,%d,%d,%d,%d", player->dice[0], player->dice[1], player->dice[2], player->dice[3], player->dice[4], player->dice[5]);

    snprintf(pl, sizeof(pl), "%d|%s|%d|%s", player->id, rolled_values, player->round_score + player->cast_score, (busted) ? "TRUE" : "FALSE");
    msg = build_message(MSG_ROLLED_DICE, pl);
    broadcast_to_room(ctx, player->room_id, msg);

    err = ERR_NONE;

    if (busted) {
        Room *room = ctx->rooms[player->room_id - 1];
        
        err = change_turn(ctx, room, player->id);

        for (int i = 0; i < 6; i++) {
            player->dice[i] = 0;
        }
    }

    return err;
}

// Bank the turn's points, reset the dice, then end the game or pass the turn.
int handle_end_turn_req(ServerContext *ctx, Player *player, const char *payload) {
    char pl[256];
    
    if (strlen(payload) != 6) {
        snprintf(pl, sizeof(pl), "%d|Invalid dice mask", ERR_INVALID_MESSAGE);
        handle_error(ctx, player, pl);
        return ERR_INVALID_MESSAGE;
    }

    int err = process_client_event(ctx, player, EV_END_TURN_REQ);
    if (err != ERR_NONE) {

        return err;
    }

    // Validate the dice the player wants to keep and count newly locked values.
    int counts[7] = {0};
    bool newly_locked = false;

    for (int i = 0; i < 6; i++) {
        if (payload[i] != '0' && payload[i] != '1') {
            snprintf(pl, sizeof(pl), "%d|Invalid dice mask", ERR_INVALID_MESSAGE);
            handle_error(ctx, player, pl);
            return ERR_INVALID_MESSAGE;
        }

        if (player->locked_dice[i] == 1 && payload[i] == '0') {
            snprintf(pl, sizeof(pl), "%d|Cannot unlock locked dice", ERR_INVALID_MESSAGE);
            handle_error(ctx, player, pl);
            return ERR_INVALID_MESSAGE;
        }

        if (payload[i] == '1' && player->locked_dice[i] == 0) {
            player->locked_dice[i] = 1; // Lock the die
            counts[player->dice[i]]++;
            newly_locked = true;
        }
    }

    if (!newly_locked) {
        snprintf(pl, sizeof(pl), "%d|Must lock at least one die", ERR_INVALID_MESSAGE);
        handle_error(ctx, player, pl);
        return ERR_INVALID_MESSAGE;
    }

    bool hot_dice = false;
    int score = current_score(counts, &hot_dice);
    player->round_score += score;

    if (!hot_dice) {
        snprintf(pl, sizeof(pl), "%d|Can lock only scoring dice", ERR_INVALID_MESSAGE);
        handle_error(ctx, player, pl);
        return ERR_INVALID_MESSAGE;
    }

    // Bank accumulated points and clear turn-only state before advancing.
    player->score += player->round_score;
    player->round_score = 0;
    player->cast_score = 0;
    for (int i = 0; i < 6; i++) {
        player->locked_dice[i] = 0;
        player->dice[i] = 0;
    }

    Room *room = ctx->rooms[player->room_id - 1];
    if (player->score >= room->score_limit) {
        err = game_over(ctx, room, player->id);
    } else {
        err = change_turn(ctx, room, player->id);
    }

    return err;
}

// Authenticate the returning player and restore the current room/game state.
int handle_reconnect_req(ServerContext *ctx, Player *player, const char *payload) {
    char *delimiter = strchr(payload, '|');
    char pl[256];
    char *msg;

    if (!delimiter) {
        snprintf(pl, sizeof(pl), "%d|Invalid payload", ERR_INVALID_MESSAGE);
        handle_error(ctx, player, pl);
        return ERR_INVALID_MESSAGE;
    }

    // Parse the player ID and session key from the reconnect payload.
    char num_str[32];
    size_t num_length = delimiter - payload;
    num_length = (num_length > sizeof(num_str) - 1) ? sizeof(num_str) - 1 : num_length;
    strncpy(num_str, payload, num_length);
    num_str[num_length] = '\0';

    char *end;
    int id = strtol(num_str, &end, 10);
    if (*end != '\0' || id < 0 || id >= ctx->max_players) {
        snprintf(pl, sizeof(pl), "%d|Invalid id", ERR_INVALID_MESSAGE);
        handle_error(ctx, player, pl);
        return ERR_INVALID_MESSAGE;
    }

    char key[32];
    if (strlen(delimiter + 1) != 31) {
        snprintf(pl, sizeof(pl), "%d|Invalid session key", ERR_INVALID_MESSAGE);
        handle_error(ctx, player, pl);
        return ERR_INVALID_MESSAGE;
    }
    strncpy(key, delimiter + 1, 32);
    key[31] = '\0';

    // Find the existing player record and verify its reconnect credential.
    Player *this_player = NULL;

    for (int i = 0; i < ctx->max_players; i++) {
        Player *play = ctx->players[i];

        if (!play) continue;

        if (play->id == id) {
            if (strncmp(play->session_key, key, 32) == 0) {
                this_player = play;
            } else {
                snprintf(pl, sizeof(pl), "%d|Session key doesn't match", ERR_PLAYER_NOT_FOUND);
                handle_error(ctx, player, pl);
                return ERR_PLAYER_NOT_FOUND;
            }

            break;
        }
    }

    if (!this_player) {
        snprintf(pl, sizeof(pl), "%d|Player with this id '%d' wasn't found", ERR_PLAYER_NOT_FOUND, id);
        msg = build_message(MSG_ERROR, pl);
        send(player->socket, msg, strlen(msg), 0);

        close(player->socket);
        player->socket = -1;
        player->state = ST_DISCONNECTED;
        return ERR_PLAYER_NOT_FOUND;
    }

    // Replace any stale connection with the newly accepted socket.
    if (this_player->socket > 0 && this_player->socket != player->socket) {
        close(this_player->socket);
        this_player->socket = -1;
    }

    this_player->socket = player->socket;
    player->socket = -1;
    player->state = ST_DISCONNECTED;
    this_player->last_activity = time(NULL);
    this_player->time_disconnected = 0;

    // Reapply the reconnect transition before restoring the player's session.
    int err = process_client_event(ctx, this_player, EV_RECONNECT_REQ);
    if (err != ERR_NONE) return err;
    if (this_player->room_id > 0) {
        Room *room = ctx->rooms[this_player->room_id - 1];

        // Restore the active turn and scores when reconnecting during a game.
        if (room && room->playing) {
            Player *active = NULL;
            for (int i = 0; i < room->capacity; i++) {
                Player *p = room->players[i];
                if (p && p->id == room->active_player) {
                    active = p;
                    break;
                }
            }

            if (active == this_player) {
                log_message(ctx, "Reconnected player restored to active game state.", LOG_INFO);
                this_player->state = ST_PLAYER_ACTIVE;
            } else {
                log_message(ctx, "Reconnected player restored to passive game state.", LOG_INFO);
                this_player->state = ST_PLAYER_PASSIVE;
            }

            char scores_buf[128] = {0};
            int j = 0;
            // Include scores only for occupied seats that are not disconnected.
            for(int i = 0; i < room->capacity; i++) {
                Player *p = room->players[i];
                if(p && p->state != ST_DISCONNECTED) {
                    if(j > 0) j += snprintf(scores_buf + j, sizeof(scores_buf) - j, ",");
                    int n = snprintf(scores_buf + j, sizeof(scores_buf) - j, "%d:%d", p->id, p->score);

                    if (n > 0) {
                        j = (n < (int)sizeof(scores_buf) - j) ? j + n : (int)sizeof(scores_buf) - 1;
                    }
                }
            }

            char dice_buf[64] = {0};
            int active_id;
            if (active != NULL) {
                // Restore this player's saved dice and locked-dice state.
                snprintf(dice_buf, sizeof(dice_buf), "%d|%d,%d,%d,%d,%d,%d|%d,%d,%d,%d,%d,%d",
                        active->round_score,
                        active->dice[0], active->dice[1], active->dice[2],
                        active->dice[3], active->dice[4], active->dice[5],
                        active->locked_dice[0], active->locked_dice[1], active->locked_dice[2],
                        active->locked_dice[3], active->locked_dice[4], active->locked_dice[5]);
                active_id = active->id;
            } else {
                // Another player is active, so no dice state needs restoring.
                snprintf(dice_buf, sizeof(dice_buf), "0||"); 
                active_id = -1;
            }

            char pl_l[512];
            snprintf(pl_l, sizeof(pl_l), "%d|%d|%s|%s",
                    room->score_limit,
                    active_id,
                    scores_buf,
                    dice_buf);

            msg = build_message(MSG_RECONNECT_OK, pl_l);
            send(this_player->socket, msg, strlen(msg), 0);

            memset(pl, 0, 256);
            snprintf(pl, sizeof(pl), "%d|%s", this_player->id, disconnect_str[RECONNECTED]);
            msg = build_message(MSG_PLAYER_STATUS, pl);
            broadcast_to_room(ctx, this_player->room_id, msg);
            log_message(ctx, "Player reconnected to an active game.", LOG_INFO);

            return ERR_NONE;
        } else {
            log_message(ctx, "Reconnected player restored to waiting-in-room state.", LOG_INFO);
            this_player->state = ST_WAITING_IN_ROOM;

            memset(pl, 0, sizeof(pl));
            snprintf(pl, sizeof(pl), "%d|%s", this_player->id, disconnect_str[RECONNECTED]);
            msg = build_message(MSG_PLAYER_STATUS, pl);
            broadcast_to_room(ctx, this_player->room_id, msg);
        }
    } else {
        log_message(ctx, "Reconnected player restored to lobby state.", LOG_INFO);
        this_player->state = ST_LOBBY;
    }

    snprintf(pl, sizeof(pl), "|||0||");
    msg = build_message(MSG_RECONNECT_OK, pl);
    send(this_player->socket, msg, strlen(msg), 0);

    return ERR_NONE;
}

// Respond to PING with PONG
int handle_ping_req(ServerContext *ctx, Player *player, const char *payload) {
    payload = payload;
    ctx = ctx;
    char *msg = build_message(MSG_PONG, ""); 
    send(player->socket, msg, strlen(msg), 0);
    return ERR_NONE;
}