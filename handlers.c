#include "handlers.h"

#include <sys/socket.h> 
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <ctype.h>  // isalnum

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
    [MSG_END_TURN_OK] = { "END_TURN_OK", false, NULL },
    [MSG_ROLLED_DICE] = { "ROLLED_DICE", true, NULL },
    [MSG_RECONNECT_REQ] = { "RECONNECT_REQ", true, handle_reconnect_req },
    [MSG_RECONNECT_OK] = { "RECONNECT_OK", true, NULL },
    [MSG_GAME_OVER] = { "GAME_OVER", true, NULL },
    [MSG_DISCONNECT_REQ] = { "DISCONNECT_REQ", true, handle_disconnect_req },
    [MSG_DISCONNECT_OK] = { "DISCONNECT_OK", false, NULL },
    [MSG_ERROR] = { "ERROR", true, NULL },
    [MSG_PING] = { "PING", false, NULL },
    [MSG_PONG] = { "PONG", false, NULL },
    [MSG_PLAYER_STATUS] = { "PLAYER_STATUS", false, NULL }
};

/* Sends a message to every connected player in a room. */
void broadcast_to_room(ServerContext *ctx, int room_id, const char *message) {
    if (room_id <= 0 || room_id >= ctx->max_rooms) return;
    
    // Room IDs are one-based, while the room array is zero-based.
    Room *room = ctx->rooms[room_id - 1];

    // Copy the message locally before sending it to each player.
    char local_msg[1024];
    size_t len = (strlen(message) < sizeof(local_msg) - 1) ? strlen(message) : sizeof(local_msg) - 1;
    strncpy(local_msg, message, len);
    local_msg[len] = '\0';
    
    for (int i = 0; i < room->capacity; i++) {
        Player *p = room->players[i];
        
        // Player must be present and currently connected
        if (p != NULL && p->socket > 0 && p->state != ST_DISCONNECTED && p->state != ST_TEMPORARILY_DISCONNECTED) {
            send(p->socket, local_msg, strlen(message), 0);
        }
    }
}

// Find the next occupied seat whose player has not disconnected permanently.
int find_next_active_player(Room *room, int current_idx) {
    if (room == NULL || room->capacity <= 0) return -1;

    for (int step = 1; step <= room->capacity; step++) {
        int idx = (current_idx + step) % room->capacity;
        Player *p = room->players[idx];

        // Skip empty seats and permanently disconnected players. Temporarily
        // disconnected players remain in the turn order so they can reconnect.
        if (p != NULL && p->state != ST_DISCONNECTED) {
            return idx;
        }
    }

    return -1; // No eligible players remain in the room.
}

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

    for (int i = 0; i < strlen(payload); i++) {
        if (!isalnum(payload[i])) {
            snprintf(pl, sizeof(pl), "%d|Invalid username", ERR_INVALID_MESSAGE);
            handle_error(ctx, player, pl);
            return ERR_INVALID_MESSAGE;
        }
    }

    int name_length = strlen(payload);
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

    close(player->socket);
    player->socket = -1;
    player->state = ST_DISCONNECTED;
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
    if (*end != '\0' || capacity <= 0 || capacity > 6) {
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

        return ERR_NONE;
    }

    return err;
}

// Choose the first eligible player and notify the room of the initial turn.
int game_start(ServerContext *ctx, Room *room) {
    // Start searching from a random seat so the opening turn is not fixed.
    int first_player_idx = find_next_active_player(room, rand() % room->capacity);
    if (first_player_idx == -1) {
        printf("No eligible players remain in room %d.\n", room->room_id);
        room->playing = false;
        return ERR_NONE;
    }

    char descs[256] = {0};
    int j = 0;
    int first_player_id;

    // Build the player list while assigning active and passive game states.
    for (int i = 0; i < room->capacity; i++) {
        Player *play = room->players[i];
        if (play->state == ST_DISCONNECTED) continue;

        j += (j == 0) ? snprintf(descs + j, sizeof(descs) - j, "%d:%s", play->id, play->username) : snprintf(descs + j, sizeof(descs) - j, ",%d:%s", play->id, play->username);

        if (i == first_player_idx && play->state == ST_WAITING_IN_ROOM) {
            first_player_id = play->id;
            play->state = ST_PLAYER_ACTIVE;
        } else if (play->state == ST_WAITING_IN_ROOM) play->state = ST_PLAYER_PASSIVE;
    }

    char pl2[512];
    snprintf(pl2, sizeof(pl2), "%d|%s", first_player_id, descs);
    char *msg = build_message(MSG_START_GAME, pl2);
    broadcast_to_room(ctx, room->room_id, msg);

    room->playing = true;
    room->active_player = first_player_id;

    return ERR_NONE;
}

int find_empty_slot_in_room(ServerContext *ctx, Room *room) {
    if (room == NULL) return -1;

    // Disallow joining if game has already started
    if (room->playing) return -1;

    // Reject joining a started or full room before searching its seats.
    if (room->player_count >= room->capacity) return -1;

    for (int i = 0; i < room->capacity; i++) {
        if (room->players[i] == NULL) {
            return i; // First available slot
        }

        if ((room->players[i])->state == ST_DISCONNECTED) {
            (room->players[i])->room_id = -1;
            room->player_count--;
            Player *dead = room->players[i];
            room->players[i] = NULL;
            remove_player_from_context(ctx, dead);
            return i;
        }
    }

    return -1; // No slot found
}

// Validate the room ID, add the player, and start a full room.
int handle_join_room_req(ServerContext *ctx, Player *player, const char *payload) {
    int room_id;
    char *end;
    room_id = strtol(payload, &end, 10);
    char *msg;

    if (*end != '\0') {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Invalid room ID", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_INVALID_MESSAGE;
    }

    if (room_id <= 0 || room_id >= ctx->room_count) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Room not found", ERR_ROOM_NOT_FOUND);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_ROOM_NOT_FOUND;
    }

    Room *room = ctx->rooms[room_id - 1];
    int idx_in_room = find_empty_slot_in_room(ctx, room);

    if (idx_in_room == -1) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|Room is full", ERR_GAME_ALREADY_STARTED);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_GAME_ALREADY_STARTED;
    }

    // Claim the seat before changing the player's state and notifying them.
    room->players[idx_in_room] = player;
    room->player_count++;

    player->room_id = room_id;

    int err = process_client_event(ctx, player, EV_JOIN_ROOM_REQ);
    if (err == ERR_NONE) {
        char pl[256];
        snprintf(pl, sizeof(pl), "%d|%d", room->room_id, room->capacity);
        msg = build_message(MSG_JOIN_ROOM_OK, pl);
        send(player->socket, msg, strlen(msg), 0);

        // A room begins play as soon as its final seat is occupied.
        if (room->player_count == room->capacity) {
            err = game_start(ctx, room);

            if (err != ERR_NONE) return err;
        }
        
        return ERR_NONE;
    }

    return err;
}

// Remove the player from their room and destroy it if it becomes empty.
int handle_leave_room_req(ServerContext *ctx, Player *player, const char *payload) {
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

bool is_busted(int counts[7]) {
    // A roll is busted when it has neither a triple nor a scoring one or five.
    for (int i = 1; i <= 6; i++) {
        if (counts[i] >= 3) {
            return false; // Not busted
        }
    }

    if (counts[1] > 0 || counts[5] > 0) {
        return false; // Not busted
    }

    return true; // Busted
}

int current_score(int counts[7], bool *hot_dice) {
    int score = 0;

    // Score triples first, removing their dice before scoring individual ones
    // and fives. A complete straight or six-of-a-kind clears all dice.
    for (int i = 1; i <= 6; i++) {
        if (counts[i] == 6) {
            score = 6000;
            *hot_dice = true;
            return score;
        }

        if (counts[i] >= 3) {
            if (i == 1) {
                score += 1000;
            } else {
                score += i * 100;
            }
            counts[i] -= 3; // Remove the three of a kind from counts
        }
    }

    // A straight scores as a set and uses all six dice.
    if (counts[1] == 1 && counts[2] == 1 && counts[3] == 1 && counts[4] == 1 && counts[5] == 1 && counts[6] == 1) {
        score += 1500; // Straight
        for (int i = 1; i <= 6; i++) {
            counts[i] = 0; // Remove all dice from counts
        }

        *hot_dice = true;
        return score;
    }

    // Score any remaining ones and fives.
    score += counts[1] * 100;
    counts[1] = 0;
    score += counts[5] * 50;
    counts[5] = 0;

    if (counts[1] == 0 && counts[2] == 0 && counts[3] == 0 && counts[4] == 0 && counts[5] == 0 && counts[6] == 0) {
        *hot_dice = true;
    }

    return score;
}

// Broadcast final scores, reset connected players, and release the room.
int game_over(ServerContext *ctx, Room *room, int winner) {
    char pl[256] = {0};
    int player_idx;
    char scores[128] = {0};
    int j = 0;

    // Collect final scores before broadcasting the winner and results.
    for (int i = 0; i < room->capacity; i++) {
        Player *play = room->players[i];
        if (play->state == ST_DISCONNECTED) continue;

        j += (j == 0) ? snprintf(scores + j, sizeof(scores) - j, "%d:%d", play->id, play->score) : snprintf(scores + j, sizeof(scores) - j, ",%d:%d", play->id, play->score);

        if (play->id == winner) player_idx = i;
    }

    snprintf(pl, sizeof(pl), "%d|%s", winner, scores);
    char *msg = build_message(MSG_GAME_OVER, pl);
    broadcast_to_room(ctx, room->room_id, msg);
    
    // Return connected players to the lobby and discard disconnected players.
    for (int i = 0; i < room->capacity; i++) {
        Player *p = room->players[i];
    
        // Reset players that still have a live connection.
        if (p != NULL && p->socket > 0 && p->state != ST_DISCONNECTED && p->state != ST_TEMPORARILY_DISCONNECTED) {
            int err = process_client_event(ctx, p, EV_GAME_OVER);
            if (err != ERR_NONE) return err;

            p->room_id = 0;
            p->score = 0;
            p->round_score = 0;
            p->cast_score = 0;
            memset(p->dice, 0, sizeof(p->dice));
            memset(p->locked_dice, 0, sizeof(p->locked_dice));
        } else if (p != NULL && p->state == ST_TEMPORARILY_DISCONNECTED) {
            remove_player_from_context(ctx, p);
        }

        room->players[i] = NULL;
    }

    destroy_room(ctx, room->room_id);
    return ERR_NONE;
}

// Notify the room of the next eligible player and current scores.
int change_turn(ServerContext *ctx, Room *room, int current_player) {
    int player_idx;
    char pl[256] = {0};
    char scores[128] = {0};
    int j = 0;

    // Gather the current scores and find the player whose turn just ended.
    for (int i = 0; i < room->capacity; i++) {
        Player *play = room->players[i];
        if (play->state == ST_DISCONNECTED) continue;

        j += (j == 0) ? snprintf(scores + j, sizeof(scores) - j, "%d:%d", play->id, play->score) : snprintf(scores + j, sizeof(scores) - j, ",%d:%d", play->id, play->score);

        if (play->id == current_player) player_idx = i;
    }

    Player *player = room->players[player_idx];

    int err = process_client_event(ctx, player, EV_CHANGE_TURN);
    if (err != ERR_NONE) return err;

    // Advance to the next eligible seat, or finish if nobody remains.
    int next_idx = find_next_active_player(room, player_idx);
    if (next_idx == -1) {
        printf("No eligible players remain in room %d.\n", room->room_id);
        err = game_over(ctx, room, current_player);
        return err;
    }

    Player *next_player = room->players[next_idx];
    room->active_player = next_player->id;

    snprintf(pl, sizeof(pl), "%d|%s", next_player->id, scores);
    char *msg = build_message(MSG_CHANGE_TURN, pl);
    broadcast_to_room(ctx, player->room_id, msg);
    
    if (next_player->state == ST_PLAYER_PASSIVE) {
        next_player->state = ST_PLAYER_ACTIVE;
    }

    return ERR_NONE;
}

// Report the error, disconnect the client, and update the game if needed.
int handle_error(ServerContext *ctx, Player *player, char *error_msg) {
    char local_msg[1024];
    size_t len = (strlen(error_msg) < sizeof(local_msg) - 1) ? strlen(error_msg) : sizeof(local_msg) - 1;
    strncpy(local_msg, error_msg, len);
    local_msg[len] = '\0';
    
    // Send the error before marking the client as permanently disconnected.
    char pl[256];
    char *msg = build_message(MSG_ERROR, local_msg);
    send(player->socket, msg, strlen(msg), 0);
    close(player->socket);
    player->socket = -1;
    player->state = ST_DISCONNECTED;

    if (player->room_id > 0) {
        memset(pl, 0, 256);
        snprintf(pl, sizeof(pl), "%d|%s", player->id, disconnect_str[LONG_DISCONNECT]);
        msg = build_message(MSG_PLAYER_STATUS, pl);
        broadcast_to_room(ctx, player->room_id, msg);

        Room *room = ctx->rooms[player->room_id - 1];

        // Decide whether the room can continue without this player.
        int connected_players = 0;
        Player *last_player;
        for (int i = 0; i < room->capacity; i++) {
            Player *play = room->players[i];

            if (play && play->state != ST_DISCONNECTED) {
                connected_players++;
                last_player = play;
            }
        }

        if (connected_players < 2) {
            if (last_player) {
                int err = game_over(ctx, room, last_player->id);
                return err;
            }

            destroy_room(ctx, player->room_id);
        } else if (room->active_player == player->id) {
            int err = change_turn(ctx, room, player->id);

            return err;
        }
    }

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
    }

    if (!newly_locked && player->round_score != 0) {
        snprintf(pl, sizeof(pl), "%d|Must lock at least one die", ERR_INVALID_MESSAGE);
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
    char *msg;
    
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
    bool busted = false;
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
    if (strlen(delimiter + 1) < 32) {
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
    remove_player_from_context(ctx, player);

    // Reapply the reconnect transition before restoring the player's session.
    int err = process_client_event(ctx, this_player, EV_RECONNECT_REQ);
    if (err != ERR_NONE) return err;
    if (this_player->room_id > 0) {
        Room *room = ctx->rooms[this_player->room_id - 1];

        // Restore the active turn and scores when reconnecting during a game.
        if (room && room->playing) {
            if (room->active_player >= 0 && room->players[room->active_player] == this_player) {
                this_player->state = ST_PLAYER_ACTIVE;
            }

            char scores_buf[128] = {0};
            int j = 0;
            // Include scores only for occupied seats that are not disconnected.
            for(int i = 0; i < room->capacity; i++) {
                Player *p = room->players[i];
                if(p && p->state != ST_DISCONNECTED) {
                    if(j > 0) j += snprintf(scores_buf + j, sizeof(scores_buf) - j, ",");
                    j += snprintf(scores_buf + j, sizeof(scores_buf) - j, "%d:%d", p->id, p->score);
                }
            }

            char dice_buf[64] = {0};
            Player *active = room->players[room->active_player];

            if (active->id == this_player->id) {
                // Restore this player's saved dice and locked-dice state.
                snprintf(dice_buf, sizeof(dice_buf), "%d|%d,%d,%d,%d,%d,%d|%d,%d,%d,%d,%d,%d",
                        this_player->round_score,
                        this_player->dice[0], this_player->dice[1], this_player->dice[2],
                        this_player->dice[3], this_player->dice[4], this_player->dice[5],
                        this_player->locked_dice[0], this_player->locked_dice[1], this_player->locked_dice[2],
                        this_player->locked_dice[3], this_player->locked_dice[4], this_player->locked_dice[5]);
            } else {
                // Another player is active, so no dice state needs restoring.
                snprintf(dice_buf, sizeof(dice_buf), "0||"); 
            }

            char pl_l[512];
            snprintf(pl_l, sizeof(pl_l), "%d|%d|%s|%s",
                    room->score_limit,
                    active->id,
                    scores_buf,
                    dice_buf);

            char *msg = build_message(MSG_RECONNECT_OK, pl_l);
            send(this_player->socket, msg, strlen(msg), 0);

            memset(pl, 0, 256);
            snprintf(pl, sizeof(pl), "%d|%s", player->id, disconnect_str[RECONNECTED]);
            msg = build_message(MSG_PLAYER_STATUS, pl);
            broadcast_to_room(ctx, player->room_id, msg);

            return ERR_NONE;
        } else {
            this_player->state = ST_WAITING_IN_ROOM;
        }
    } else {
        this_player->state = ST_LOBBY;
    }

    snprintf(pl, sizeof(pl), "|||0||");
    msg = build_message(MSG_RECONNECT_OK, pl);
    send(this_player->socket, msg, strlen(msg), 0);

    return ERR_NONE;
}