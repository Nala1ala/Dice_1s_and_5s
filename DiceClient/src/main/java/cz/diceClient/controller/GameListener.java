package cz.diceClient.controller;

import cz.diceClient.model.GameState;

public interface GameListener {
    void onStateUpdated(GameState state);
    void onServerError(int errorCode, String message);
    void onInfoMessage(String message);
}
