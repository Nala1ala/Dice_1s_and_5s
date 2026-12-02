package cz.diceClient.model;

/** Public information about a player in a room. */
public record PlayerInfo(
        int id,
        String username,
        int totalScore,
        boolean connected
) {
    public PlayerInfo withScore(int newScore) {
        return new PlayerInfo(id, username, newScore, connected);
    }

    public PlayerInfo withConnected(boolean isConnected) {
        return new PlayerInfo(id, username, totalScore, isConnected);
    }
}
