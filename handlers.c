#include "handlers.h"

#include <sys/socket.h> 

int handle_connect_req(ServerContext *ctx, Player *player, const char *payload) {
    char *delimiter = strchr(payload, '|');
    char pl[256];
    char *msg;

    if (delimiter) {
        snprintf(pl, sizeof(pl), "%d|Invalid payload", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);
        send(player->socket, msg, strlen(msg), 0);
        close(player->socket);
        player->state = ST_DISCONNECTED;
        return ERR_INVALID_MESSAGE;
    }

    for (int i = 0; i < strlen(payload); i++) {
        if (!isalnum(payload[i])) {
            snprintf(pl, sizeof(pl), "%d|Invalid username", ERR_INVALID_MESSAGE);
            msg = build_message(MSG_ERROR, pl);
            send(player->socket, msg, strlen(msg), 0);
            close(player->socket);
            player->state = ST_DISCONNECTED;
            return ERR_INVALID_MESSAGE;
        }
    }

    int name_length = strlen(payload);
    name_length = (name_length > sizeof(player->username) - 1) ? sizeof(player->username) - 1 : name_length;
    memset(player->username, 0, sizeof(player->username));
    strncpy(player->username, payload, name_length);
    player->username[name_length] = '\0';

    int err = process_client_event(player, EV_CONNECT_REQ);
    if (err == ERR_NONE) {
        sprintf(pl, "%d|%s", player->id, player->session_key);
        msg = build_message(MSG_CONNECT_OK, pl);
        send(player->socket, msg, strlen(msg), 0);

        return ERR_NONE;
    }

    return err;
}

int handle_disconnect_req(ServerContext *ctx, Player *player, const char *payload) {
    if (process_client_event(player, EV_DISCONNECT_REQ) != ERR_NONE) {
        printf("ERROR: Invalid transition from state %d with event %d. Disconnecting client.\n",
               player->state, EV_DISCONNECT_REQ);

        char pl[256];
        sprintf(pl, "%d|Invalid transition", ERR_INVALID_TRANSITION);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        close(player->socket);
        player->state = ST_DISCONNECTED;

        return ERR_INVALID_TRANSITION;
    }

    close(player->socket);
    player->state = ST_DISCONNECTED;
    return ERR_NONE;
}

int handle_create_room_req(ServerContext *ctx, Player *player, const char *payload) {
char *msg;

    if (ctx->room_count - 1 >= ctx->max_rooms) {
        char pl[256];
        sprintf(pl, "%d|Room limit reached", ERR_ROOM_LIMIT_REACHED);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_ROOM_LIMIT_REACHED;
    }

    int capacity, score_limit, end;
    char *delimiter = strchr(payload, '|');
    if (!delimiter) {
        char pl[256];
        sprintf(pl, "%d|Invalid payload", ERR_INVALID_MESSAGE);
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
        sprintf(pl, "%d|Invalid capacity", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_INVALID_MESSAGE;
    }

    score_limit = strtol(delimiter + 1, &end, 10);
    if (*end != '\0' || score_limit <= 0) {
        char pl[256];
        sprintf(pl, "%d|Invalid score limit", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_INVALID_MESSAGE;
    }

    Room *new_room = new_room(capacity, score_limit);
    if (!new_room) {
        char pl[256];
        sprintf(pl, "%d|Failed to create room", ERR_ROOM_NOT_FOUND);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_ROOM_NOT_FOUND;
    }

    ctx->rooms[ctx->room_count - 1] = *new_room;
    ctx->room_count++;

    int err = process_client_event(player, EV_CREATE_ROOM_REQ);

    if (err == ERR_NONE) {
        char pl[256];
        sprintf(pl, "%d", new_room->room_id);
        msg = build_message(MSG_CREATE_ROOM_OK, pl);
        send(player->socket, msg, strlen(msg), 0);

        new_room->players[0] = *player;
        new_room->player_count++;
        player->room_id = new_room->room_id;

        return ERR_NONE;
    }

    return err;
}

int handle_join_room_req(ServerContext *ctx, Player *player, const char *payload) {
    int room_id, end;
    room_id = strtol(payload, &end, 10);
    char *msg;

    if (*end != '\0') {
        char pl[256];
        sprintf(pl, "%d|Invalid room ID", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_INVALID_MESSAGE;
    }

    if (room_id <= 0 || room_id >= ctx->room_count) {
        char pl[256];
        sprintf(pl, "%d|Room not found", ERR_ROOM_NOT_FOUND);
        masg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_ROOM_NOT_FOUND;
    }

    Room *room = ctx->rooms[room_id - 1];
    if (room->player_count >= room->capacity || room->playing) {
        char pl[256];
        sprintf(pl, "%d|Room is full", ERR_GAME_ALREADY_STARTED);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        return ERR_GAME_ALREADY_STARTED;
    }

    room->players[room->player_count] = *player;
    room->player_count++;

    player->room_id = room_id;

    int err = process_client_event(player, EV_JOIN_ROOM_REQ);
    if (err == ERR_NONE) {
       char pl[256];
        sprintf(pl, "%d|%d", room->room_id, room->capacity);
        msg = build_message(MSG_JOIN_ROOM_OK, pl);
        send(player->socket, msg, strlen(msg), 0);
        
        return ERR_NONE;
    }

    return err;
}

bool is_busted(int counts[7]) {
    // Check for three of a kind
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

    // Check for three of a kind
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

    if (counts[1] == 1 && counts[2] == 1 && counts[3] == 1 && counts[4] == 1 && counts[5] == 1 && counts[6] == 1) {
        score += 1500; // Straight
        for (int i = 1; i <= 6; i++) {
            counts[i] = 0; // Remove all dice from counts
        }

        *hot_dice = true;
        return score;
    }

    // Add points for remaining ones and fives
    score += counts[1] * 100;
    score += counts[5] * 50;

    if (counts[1] == 0 && counts[2] == 0 && counts[3] == 0 && counts[4] == 0 && counts[5] == 0 && counts[6] == 0) {
        *hot_dice = true;
    }

    return score;
}

void broadcast_to_room(ServerContext *ctx, int room_id, const char *message) {
    if (room_id < 0 || room_id >= ctx->max_rooms) return;
    
    Room *room = &ctx->rooms[room_id];
    
    // Předpokládáme, že struktura Room má pole ukazatelů na hráče: Player* players[6];
    for (int i = 0; i < room->capacity; i++) {
        Player *p = room->players[i];
        
        // Hráč tam musí být a musí mít navázané spojení (není odpojený)
        if (p != NULL && p->socket_fd > 0 && p->current_state != ST_DISCONNECTED) {
            send(p->socket_fd, message, strlen(message), 0);
        }
    }
}

int handle_roll_dice_req(ServerContext *ctx, Player *player, const char *payload) {
    char pl[256];
    char *msg;
    
    if (strlen(payload) != 6) {
        snprintf(pl, sizeof(pl), "%d|Invalid dice mask", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);
        send(player->socket, msg, strlen(msg), 0);
        close(player->socket);
        player->state = ST_DISCONNECTED;
        return ERR_INVALID_MESSAGE;
    }

    int err = process_client_event(player, EV_ROLL_DICE_REQ);
    if (err != ERR_NONE) {
        printf("ERROR: Invalid transition from state %d with event %d. Disconnecting client.\n",
               player->state, EV_ROLL_DICE_REQ);

        sprintf(pl, "%d|Invalid transition", ERR_INVALID_TRANSITION);
        msg = build_message(MSG_ERROR, pl);

        send(player->socket, msg, strlen(msg), 0);
        close(player->socket);
        player->state = ST_DISCONNECTED;

        return ERR_INVALID_TRANSITION;
    }

    int counts[7] = {0}; // counts[0] is unused, counts[1] to counts[6] for dice values 1-6
    int dice_to_throw[6] = {0};
    int dice_to_throw_count = 0;
    bool newly_locked = false;

    for (int i = 0; i < 6; i++) {
        if (payload[i] != '0' && payload[i] != '1') {
            snprintf(pl, sizeof(pl), "%d|Invalid dice mask", ERR_INVALID_MESSAGE);
            msg = build_message(MSG_ERROR, pl);
            send(player->socket, msg, strlen(msg), 0);
            close(player->socket);
            player->state = ST_DISCONNECTED;
            return ERR_INVALID_MESSAGE;
        }

        if (player->locked_dice[i] == 1 && payload[i] == '0') {
            snprintf(pl, sizeof(pl), "%d|Cannot unlock locked dice", ERR_INVALID_MESSAGE);
            msg = build_message(MSG_ERROR, pl);
            send(player->socket, msg, strlen(msg), 0);
            close(player->socket);
            player->state = ST_DISCONNECTED;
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

    if (!newly_locked) {
        snprintf(pl, sizeof(pl), "%d|Must lock at least one die", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);
        send(player->socket, msg, strlen(msg), 0);
        close(player->socket);
        player->state = ST_DISCONNECTED;
        return ERR_INVALID_MESSAGE;
    }

    if (dice_to_throw_count == 0) {
        dice_to_throw_count = 6;

        for (int i = 0; i < 6; i++) {
            player->locked_dice[i] = 0;
            dice_to_throw[i] = 0;
        }
    }

    bool hot_dice = false;
    bool busted = false;
    int score = current_score(counts, &hot_dice);
    player->round_score += score;

    if (!hot_dice) {
        snprintf(pl, sizeof(pl), "%d|Can lock only scoring dice", ERR_INVALID_MESSAGE);
        msg = build_message(MSG_ERROR, pl);
        send(player->socket, msg, strlen(msg), 0);
        close(player->socket);
        player->state = ST_DISCONNECTED;
        return ERR_INVALID_MESSAGE;
    }

    hot_dice = false;
    player->cast_score = 0;
    for (int i = 1; i < 7; i++) {
        counts[i] = 0;
    }

    for (int i = 0; i < 6; i++) {
        if (dice_to_throw[i] == 1) {
            int die_value = (rand() % 6) + 1; // Random value between 1 and 6
            player->dice[i] = die_value;
            counts[die_value]++;
        }
    }

    if (is_busted(counts)) {
        player->round_score = 0;
        player->cast_score = 0;

        for (int i = 0; i < 6; i++) player->locked_dice[i] = 0;

        busted = true;
    } else {
        score = current_score(counts, &hot_dice);
        player->cast_score += score;
    }

    char rolled_values[12] = {0};
    int j = 0;

    for (int i = 0; i < 6; i++) {
        if (dice_to_throw[i] == 1) {
            if (j == 0) rolled_values[j++] = '0' + player->dice[i];
            else {
                rolled_values[j++] = ',';
                rolled_values[j++] = '0' + player->dice[i];
            }
        }
    }

    snprintf(pl, sizeof(pl), "%d|%s|%d|%s", player->id, rolled_values, player->round_score + player->cast_score, (busted) ? "TRUE" : "FALSE");
    msg = build_message(MSG_ROLLED_DICE, pl);
    broadcast_to_room(ctx, player->room_id, msg);

    return ERR_NONE;
}

int handle_end_turn_req(ServerContext *ctx, Player *player, const char *payload) {

}

int handle_reconnect_req(ServerContext *ctx, Player *player, const char *payload) {
    
}