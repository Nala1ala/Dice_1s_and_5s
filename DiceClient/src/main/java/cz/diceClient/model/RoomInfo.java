package cz.diceClient.model;

public record RoomInfo(
        int roomId,
        int capacity,
        int playerCount,
        int scoreLimit,
        boolean playing
) {}
