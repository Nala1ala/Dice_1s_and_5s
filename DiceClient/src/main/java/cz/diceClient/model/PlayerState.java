package cz.diceClient.model;

import java.util.EnumSet;
import java.util.Set;

/**
 * Connection and gameplay states used by the client state machine.
 * Allowed transitions are explicit so invalid server or UI state changes are rejected.
 */
public enum PlayerState {
    DISCONNECTED,
    CONNECTED,
    LOBBY,
    WAITING_IN_ROOM,
    PLAYING_ACTIVE,
    PLAYING_PASSIVE,
    RECONNECTING;

    /** Returns the states that this state may transition to under client rules. */
    public Set<PlayerState> allowedNextStates() {
        return switch (this) {
            case DISCONNECTED -> EnumSet.of(CONNECTED);
            case CONNECTED -> EnumSet.of(LOBBY, DISCONNECTED);
            case RECONNECTING -> EnumSet.of(
                    LOBBY, WAITING_IN_ROOM, PLAYING_ACTIVE, PLAYING_PASSIVE, DISCONNECTED
            );
            case LOBBY -> EnumSet.of(WAITING_IN_ROOM, RECONNECTING, DISCONNECTED);
            case WAITING_IN_ROOM -> EnumSet.of(
                    LOBBY, PLAYING_ACTIVE, PLAYING_PASSIVE, RECONNECTING, DISCONNECTED
            );
            case PLAYING_ACTIVE -> EnumSet.of(PLAYING_PASSIVE, LOBBY, RECONNECTING, DISCONNECTED);
            case PLAYING_PASSIVE -> EnumSet.of(
                    PLAYING_ACTIVE, PLAYING_PASSIVE, LOBBY, RECONNECTING, DISCONNECTED
            );
        };
    }

    /** Reports whether a direct transition to the supplied state is permitted. */
    public boolean canTransition(PlayerState target) {
        return target != null && allowedNextStates().contains(target);
    }

    /** Reports whether this state represents a room before or during play. */
    public boolean isInRoom() {
        return this == WAITING_IN_ROOM || this == PLAYING_ACTIVE || this == PLAYING_PASSIVE;
    }

    /** Reports whether the player is currently an active or passive game participant. */
    public boolean isPlaying() {
        return this == PLAYING_ACTIVE || this == PLAYING_PASSIVE;
    }
}
