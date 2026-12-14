package cz.diceClient.controller;

import cz.diceClient.model.GameState;
import cz.diceClient.model.PlayerInfo;

import java.util.List;

/** Receives state changes and messages intended for the user interface. */
public interface GameListener {
    void onStateUpdated(GameState state);
    void onServerError(int errorCode, String message);
    void onInfoMessage(String message);
    void onGameOver(int winnerId, List<PlayerInfo> finalStandings);
    void onRollBusted(int playerId, String playerName, int[] dice);
}
