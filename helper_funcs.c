/*
 * Shared game and connection helpers:
 * implements turn changes, room broadcasts, scoring helpers, and disconnect handling.
 */

#include "helper_funcs.h"
#include "logger.h"

#include <sys/socket.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>     // close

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
static int find_next_active_player(Room *room, int current_idx) {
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
    int first_player_id = -1;

    // Build the player list while assigning active and passive game states.
    for (int i = 0; i < room->capacity; i++) {
        Player *play = room->players[i];
        if (!play || play->state == ST_DISCONNECTED) continue;

        j += (j == 0) ? snprintf(descs + j, sizeof(descs) - j, "%d:%s", play->id, play->username) : snprintf(descs + j, sizeof(descs) - j, ",%d:%s", play->id, play->username);

        if (i == first_player_idx && play->state == ST_WAITING_IN_ROOM) {
            first_player_id = play->id;
            char log_text[112];
            snprintf(log_text, sizeof(log_text),
                     "Player %d state changed: WAITING_IN_ROOM -> PLAYER_ACTIVE (game started).",
                     play->id);
            log_message(ctx, log_text, LOG_DEBUG);
            play->state = ST_PLAYER_ACTIVE;
        } else if (play->state == ST_WAITING_IN_ROOM) {
            char log_text[114];
            snprintf(log_text, sizeof(log_text),
                     "Player %d state changed: WAITING_IN_ROOM -> PLAYER_PASSIVE (game started).",
                     play->id);
            log_message(ctx, log_text, LOG_DEBUG);
            play->state = ST_PLAYER_PASSIVE;
        }
    }

    if (first_player_id == -1) {
        room->playing = false;
        return ERR_NONE;
    }

    room->playing = true;
    room->active_player = first_player_id;

    char pl2[512];
    snprintf(pl2, sizeof(pl2), "%d|%s", first_player_id, descs);
    char *msg = build_message(MSG_START_GAME, pl2);
    broadcast_to_room(ctx, room->room_id, msg);

    char log_text[128];
    snprintf(log_text, sizeof(log_text), "Game started in room %d; player %d has the first turn.",
             room->room_id, first_player_id);
    log_message(ctx, log_text, LOG_INFO);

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
    int couples = 0;

    // Score triples first, removing their dice before scoring individual ones and fives.
    // A complete straight or six-of-a-kind clears all dice.
    // Add up number of doubles.
    for (int i = 1; i <= 6; i++) {
        if (counts[i] == 6) {
            score = 6000;
            for (int i = 1; i <= 6; i++) {
                counts[i] = 0; // Remove all dice from counts
            }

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

        if (counts[i] == 2) {
            couples++;
        }
    }

    // Three doubles scores as a set and uses all six dice.
    if (couples == 3) {
        score = 1500;
        for (int i = 1; i <= 6; i++) {
            counts[i] = 0; // Remove all dice from counts
        }

        *hot_dice = true;
        return score;
    }

    // A straight scores as a set and uses all six dice.
    if (counts[1] == 1 && counts[2] == 1 && counts[3] == 1 && counts[4] == 1 && counts[5] == 1 && counts[6] == 1) {
        score += 2000; // Straight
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
    char log_text[128];
    if (winner >= 0) {
        snprintf(log_text, sizeof(log_text), "Game in room %d ended; player %d won.", room->room_id, winner);
    } else {
        snprintf(log_text, sizeof(log_text), "Game in room %d ended without a winner.", room->room_id);
    }
    log_message(ctx, log_text, LOG_INFO);

    char pl[256] = {0};
    char scores[128] = {0};
    int j = 0;

    // Collect final scores before broadcasting the winner and results.
    for (int i = 0; i < room->capacity; i++) {
        Player *play = room->players[i];
        if (!play || play->state == ST_DISCONNECTED) continue;

        if (j < (int)sizeof(scores) - 1) {
            int n = snprintf(scores + j, sizeof(scores) - j,
                             (j == 0) ? "%d:%d" : ",%d:%d", play->id, play->score);
            if (n > 0) {
                j = (n < (int)sizeof(scores) - j) ? j + n : (int)sizeof(scores) - 1;
            }
        }
    }

    snprintf(pl, sizeof(pl), "%d|%s", winner, scores);
    char *msg = build_message(MSG_GAME_OVER, pl);
    broadcast_to_room(ctx, room->room_id, msg);
    
    // Return connected players to the lobby and discard disconnected players.
    for (int i = 0; i < room->capacity; i++) {
        Player *p = room->players[i];
        room->players[i] = NULL;
    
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
    int player_idx = -1;
    char pl[256] = {0};
    char scores[128] = {0};
    int j = 0;

    // Gather the current scores and find the player whose turn just ended.
    for (int i = 0; i < room->capacity; i++) {
        Player *play = room->players[i];
        if (!play) continue;

        if (play->id == current_player) player_idx = i;

        if (play->state == ST_DISCONNECTED) continue;

        j += (j == 0) ? snprintf(scores + j, sizeof(scores) - j, "%d:%d", play->id, play->score) : snprintf(scores + j, sizeof(scores) - j, ",%d:%d", play->id, play->score);
    }

    int next_idx;
    if (player_idx == -1) {
        // Active player was already removed: pick the next eligible player without skipping them.
        next_idx = find_next_active_player(room, 0);
    } else {
        Player *player = room->players[player_idx];
        if (player != NULL && player->state != ST_DISCONNECTED && player->state != ST_TEMPORARILY_DISCONNECTED) {
            int err = process_client_event(ctx, player, EV_CHANGE_TURN);
            if (err != ERR_NONE) return err;
        }
        next_idx = find_next_active_player(room, player_idx);
    }

    if (next_idx == -1) {
        printf("No eligible players remain in room %d.\n", room->room_id);
        int err = game_over(ctx, room, current_player);
        return err;
    }

    Player *next_player = room->players[next_idx];
    room->active_player = next_player->id;

    snprintf(pl, sizeof(pl), "%d|%s", next_player->id, scores);
    char *msg = build_message(MSG_CHANGE_TURN, pl);
    broadcast_to_room(ctx, room->room_id, msg);
    
    if (next_player->state == ST_PLAYER_PASSIVE) {
        char log_text[96];
        snprintf(log_text, sizeof(log_text),
                 "Player %d state changed: PLAYER_PASSIVE -> PLAYER_ACTIVE (turn change).",
                 next_player->id);
        log_message(ctx, log_text, LOG_DEBUG);
        next_player->state = ST_PLAYER_ACTIVE;
    }

    return ERR_NONE;
}

void handle_short_disconnect(ServerContext *ctx, Player *p) {
    if (ctx == NULL || p == NULL) return;

    if (p->socket > 0) {
        close(p->socket);
        p->socket = -1;
    }

    if (p->room_id > 0) {
        char log_text[128];
        snprintf(log_text, sizeof(log_text), "Player %d temporarily disconnected from room %d.",
                 p->id, p->room_id);
        log_message(ctx, log_text, LOG_WARNING);
        p->state = ST_TEMPORARILY_DISCONNECTED;
        p->time_disconnected = time(NULL);

        char pl[256];
        snprintf(pl, sizeof(pl), "%d|%s", p->id, disconnect_str[SHORT_DISCONNECT]);
        char *msg = build_message(MSG_PLAYER_STATUS, pl);
        broadcast_to_room(ctx, p->room_id, msg);
    } else {
        char log_text[96];
        snprintf(log_text, sizeof(log_text), "Player %d disconnected from the lobby.", p->id);
        log_message(ctx, log_text, LOG_WARNING);
        p->state = ST_DISCONNECTED;
    }
}

void handle_long_disconnect(ServerContext *ctx, Player *p) {
    if (ctx == NULL || p == NULL) return;

    if (p->socket > 0) {
        close(p->socket);
        p->socket = -1;
    }

    if (p->room_id > 0) {
        char log_text[128];
        snprintf(log_text, sizeof(log_text), "Player %d permanently disconnected from room %d.",
                 p->id, p->room_id);
        log_message(ctx, log_text, LOG_INFO);
        p->state = ST_DISCONNECTED;
        p->time_disconnected = time(NULL);

        char pl[256];
        snprintf(pl, sizeof(pl), "%d|%s", p->id, disconnect_str[LONG_DISCONNECT]);
        char *msg = build_message(MSG_PLAYER_STATUS, pl);
        broadcast_to_room(ctx, p->room_id, msg);

        if (p->room_id <= ctx->max_rooms) {
            Room *room = ctx->rooms[p->room_id - 1];
            if (room != NULL) {
                if (!room->playing) {
                    for (int r = 0; r < room->capacity; r++) {
                        if (room->players[r] == p) {
                            room->players[r] = NULL;
                            if (room->player_count > 0) room->player_count--;
                            break;
                        }
                    }

                    if (room->player_count == 0) {
                        destroy_room(ctx, p->room_id);
                    }
                    return;
                }

                int connected = 0;
                Player *last_play = NULL;
                for(int r = 0; r < room->capacity; r++) {
                    if (room->players[r] && room->players[r]->state != ST_DISCONNECTED) {
                        connected++;
                        last_play = room->players[r];
                    }
                }
                
                if (connected < 2 && last_play != NULL && room->playing) {
                    game_over(ctx, room, last_play->id);
                } else if (connected < 2) {
                    destroy_room(ctx, p->room_id);
                } else if (room->active_player == p->id) {
                    change_turn(ctx, room, p->id);
                }
            }
        }
    } else {
        char log_text[96];
        snprintf(log_text, sizeof(log_text), "Player %d permanently disconnected.", p->id);
        log_message(ctx, log_text, LOG_INFO);
        p->state = ST_DISCONNECTED;
    }
}

// Report the error, disconnect the client, and update the game if needed.
int handle_error(ServerContext *ctx, Player *player, char *error_msg) {
    char local_msg[1024];
    size_t len = (strlen(error_msg) < sizeof(local_msg) - 1) ? strlen(error_msg) : sizeof(local_msg) - 1;
    strncpy(local_msg, error_msg, len);
    local_msg[len] = '\0';

    char log_text[128];
    snprintf(log_text, sizeof(log_text), "Request error for player %d: %.80s",
             player->id, local_msg);
    log_message(ctx, log_text, LOG_WARNING);
    
    // Send the error before marking the client as permanently disconnected.
    if (player->socket > 0) {
       char *msg = build_message(MSG_ERROR, local_msg);
        send(player->socket, msg, strlen(msg), 0); 
    }
    
    handle_long_disconnect(ctx, player);
    return ERR_NONE;
}
