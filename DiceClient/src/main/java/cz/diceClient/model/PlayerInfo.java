package cz.diceClient.model;

public record PlayerInfo(
        int id,
        String username,
        int totalScore,
        ConnectionStatus status
) {
    public enum ConnectionStatus {
        CONNECTED("Connected"),
        TEMPORARILY_DISCONNECTED("Temporarily disconnected"),
        PERMANENTLY_DISCONNECTED("Permanently disconnected");

        private final String displayText;

        ConnectionStatus(String displayText) {
            this.displayText = displayText;
        }

        public String getDisplayText() {
            return displayText;
        }
    }

    public PlayerInfo(int id, String username, int totalScore, boolean connected) {
        this(id, username, totalScore,
                connected ? ConnectionStatus.CONNECTED : ConnectionStatus.PERMANENTLY_DISCONNECTED);
    }

    public boolean connected() {
        return status == ConnectionStatus.CONNECTED;
    }

    public PlayerInfo withScore(int newScore) {
        return new PlayerInfo(id, username, newScore, status);
    }

    public PlayerInfo withStatus(ConnectionStatus newStatus) {
        return new PlayerInfo(id, username, totalScore, newStatus);
    }

    public PlayerInfo withConnected(boolean connected) {
        return withStatus(connected ? ConnectionStatus.CONNECTED : ConnectionStatus.PERMANENTLY_DISCONNECTED);
    }
}