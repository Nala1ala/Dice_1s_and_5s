package cz.diceClient.model;

import java.util.EnumSet;
import java.util.Set;

/** Connection and gameplay states used by the client state machine. */
public enum PlayerState {
    DISCONNECTED,
    CONNECTED,
    LOBBY,
    WAITING_IN_ROOM,
    PLAYING_ACTIVE,
    PLAYING_PASSIVE,
    RECONNECTING;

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

    public boolean canTransition(PlayerState target) {
        return target != null && allowedNextStates().contains(target);
    }

    public boolean isInRoom() {
        return this == WAITING_IN_ROOM || this == PLAYING_ACTIVE || this == PLAYING_PASSIVE;
    }

    public boolean isPlaying() {
        return this == PLAYING_ACTIVE || this == PLAYING_PASSIVE;
    }
}
