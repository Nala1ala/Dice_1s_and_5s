package cz.diceClient.controller;

import cz.diceClient.model.GameState;

/** Receives state changes and messages intended for the user interface. */
public interface GameListener {
    void onStateUpdated(GameState state);
    void onServerError(int errorCode, String message);
    void onInfoMessage(String message);
}
