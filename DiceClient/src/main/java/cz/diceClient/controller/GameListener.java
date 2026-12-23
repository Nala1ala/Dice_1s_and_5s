package cz.diceClient.controller;

import cz.diceClient.model.GameState;
import cz.diceClient.model.PlayerInfo;

import java.util.List;

/** Receives state changes and messages intended for the user interface. */
public interface GameListener {
    /** Receives a complete state snapshot after a client or server state change. */
    void onStateUpdated(GameState state);
    /** Receives protocol or connection errors and their optional server error code. */
    void onServerError(int errorCode, String message);
    /** Receives informational status text for transient UI feedback. */
    void onInfoMessage(String message);
    /** Receives final standings when the server ends the match. */
    void onGameOver(int winnerId, List<PlayerInfo> finalStandings);
    /** Receives the details of a bust for UI animation or persistent bust feedback. */
    void onRollBusted(int playerId, String playerName, int[] dice);
}
