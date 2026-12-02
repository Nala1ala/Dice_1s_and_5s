package cz.diceClient.model;

/** Summary of a room available to join from the lobby. */
public record RoomInfo(
        int roomId,
        int capacity,
        int playerCount,
        int scoreLimit,
        boolean playing
) {}
