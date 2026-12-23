package cz.diceClient.model;

/** Immutable player snapshot; update helpers return a replacement record. */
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

        /** Returns the human-readable status label used by the UI. */
        public String getDisplayText() {
            return displayText;
        }
    }

    public PlayerInfo(int id, String username, int totalScore, boolean connected) {
        this(id, username, totalScore,
                connected ? ConnectionStatus.CONNECTED : ConnectionStatus.PERMANENTLY_DISCONNECTED);
    }

    /** Reports whether this snapshot represents an active network connection. */
    public boolean connected() {
        return status == ConnectionStatus.CONNECTED;
    }

    /** Returns a copy with an updated total score. */
    public PlayerInfo withScore(int newScore) {
        return new PlayerInfo(id, username, newScore, status);
    }

    /** Returns a copy with an updated connection status. */
    public PlayerInfo withStatus(ConnectionStatus newStatus) {
        return new PlayerInfo(id, username, totalScore, newStatus);
    }

    /** Returns a copy with a status derived from a boolean connection result. */
    public PlayerInfo withConnected(boolean connected) {
        return withStatus(connected ? ConnectionStatus.CONNECTED : ConnectionStatus.PERMANENTLY_DISCONNECTED);
    }
}