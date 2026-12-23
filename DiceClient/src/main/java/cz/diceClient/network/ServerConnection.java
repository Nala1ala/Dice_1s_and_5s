package cz.diceClient.network;

/** Receives connection lifecycle and raw-message events from the network layer. */
public interface ServerConnection {
    /** Called after the socket is connected and protocol streams are ready. */
    void onConnected();
    /** Called once for each complete newline-delimited protocol frame. */
    void onMessageReceived(String rawLine);
    /** Called when the socket closes or the heartbeat detects a dead connection. */
    void onDisconnected(String reason);
}
