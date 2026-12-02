package cz.diceClient.network;

/** Callbacks from the network client to its connection owner. */
public interface ServerConnection {
    void onConnected();
    void onMessageReceived(String rawLine);
    void onDisconnected(String reason);
}
