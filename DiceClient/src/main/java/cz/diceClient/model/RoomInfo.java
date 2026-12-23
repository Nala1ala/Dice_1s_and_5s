package cz.diceClient.model;

/**
 * Immutable lobby summary; it does not contain the room's full player state.
 *
 * @param roomId stable server room identifier
 * @param capacity maximum player seats
 * @param playerCount currently occupied seats
 * @param scoreLimit target score for the match
 * @param playing whether the room has already started
 */
public record RoomInfo(
        int roomId,
        int capacity,
        int playerCount,
        int scoreLimit,
        boolean playing
) {}
