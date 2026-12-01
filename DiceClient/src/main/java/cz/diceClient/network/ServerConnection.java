package cz.diceClient.network;

public interface ServerConnection {
    void onConnected();
    void onMessageReceived(String rawLine);
    void onDisconnected(String reason);
}
