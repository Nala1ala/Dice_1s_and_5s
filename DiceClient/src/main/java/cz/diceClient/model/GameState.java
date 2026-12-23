package cz.diceClient.model;

import java.util.*;

/**
 * Holds the client-side view of a session and its current game state.
 * Network updates mutate this object, while collection and array accessors
 * expose snapshots or read-only views where callers should not edit state directly.
 */
public class GameState {
    private PlayerState state = PlayerState.DISCONNECTED;

    // Local player
    private int myPlayerId = -1;
    private String myUsername;
    private String sessionKey;

    // Players in the room including self
    private int roomId = -1;
    private int scoreLimit = 0;
    private int capacity = 0;
    private final List<RoomInfo> availableRooms = new ArrayList<>();
    private final Map<Integer, PlayerInfo> roomPlayers = new LinkedHashMap<>();

    // Current turn state
    private int activePlayerId = -1;
    private final int[] dice = new int[6];
    private final boolean[] lockedDice = new boolean[6];
    private int currentTurnScore = 0;
    private boolean lastRollBusted = false;

    /** Returns the client's current position in the session state machine. */
    public PlayerState getState() {
        return state;
    }

    /** Updates the state directly; protocol code should normally use {@link #transitionTo}. */
    public void setState(PlayerState state) {
        this.state = state;
    }

    /** Returns an immutable lobby room snapshot list. */
    public List<RoomInfo> getAvailableRooms() {
        return Collections.unmodifiableList(availableRooms);
    }

    /** Replaces the lobby room list with a defensive copy of the supplied rooms. */
    public void setAvailableRooms(List<RoomInfo> rooms) {
        this.availableRooms.clear();
        if (rooms != null) {
            this.availableRooms.addAll(rooms);
        }
    }

    /** Clears session identity before a new login attempt. */
    public void prepareLogin(String username) {
        this.myPlayerId = -1;
        this.myUsername = username;
        this.sessionKey = null;
    }

    /** Stores the stable player ID and reconnect key returned by the server. */
    public void initSession(int playerId, String reconnectKey) {
        this.myPlayerId = playerId;
        this.sessionKey = reconnectKey;
    }

    /**
     * Clears turn-only state.
     * This keeps room and session identity while removing dice, locks, scores, and the active player.
     */
    public void resetTurn() {
        this.activePlayerId = -1;
        Arrays.fill(this.dice, 0);
        Arrays.fill(this.lockedDice, false);
        this.currentTurnScore = 0;
        this.lastRollBusted = false;
    }

    /** Leaves the room and clears all room and turn state. */
    public void resetRoomAndTurn() {
        this.roomId = -1;
        this.scoreLimit = 0;
        this.capacity = 0;
        this.roomPlayers.clear();
        resetTurn();
    }

    /** Removes lobby-only room summaries without changing session or game identity. */
    public void clearAvailableRooms() {
        this.availableRooms.clear();
    }

    /** Fully resets the object to a disconnected, unauthenticated state. */
    public void resetAll() {
        this.myPlayerId = -1;
        this.myUsername = null;
        this.sessionKey = null;
        resetRoomAndTurn();
        this.state = PlayerState.DISCONNECTED;
        this.availableRooms.clear();
    }

    /** Returns the stable player ID assigned by the server, or -1 outside a session. */
    public int getMyPlayerId() { return myPlayerId; }
    /** Updates the stable local player ID. */
    public void setMyPlayerId(int myPlayerId) { this.myPlayerId = myPlayerId; }
    /** Returns the username supplied during login. */
    public String getMyUsername() { return myUsername; }
    /** Returns the reconnect credential used for automatic session recovery. */
    public String getSessionKey() { return sessionKey; }
    /** Returns the local player's room snapshot. */
    public PlayerInfo getSelf() {
        return roomPlayers.get(myPlayerId);
    }

    /** Returns the active room ID, or -1 outside a room. */
    public int getRoomId() { return roomId; }
    /** Updates the active room ID. */
    public void setRoomId(int roomId) { this.roomId = roomId; }

    /** Returns the room snapshot's winning score limit. */
    public int getScoreLimit() { return scoreLimit; }
    /** Updates the winning score limit. */
    public void setScoreLimit(int scoreLimit) { this.scoreLimit = scoreLimit; }

    /** Returns the configured room capacity. */
    public int getCapacity() {
        return capacity;
    }
    /** Updates the configured room capacity. */
    public void setCapacity(int capacity) { this.capacity = capacity; }

    /** Returns immutable player snapshots for UI and controller reads. */
    public Collection<PlayerInfo> getRoomPlayers() { return Collections.unmodifiableCollection(roomPlayers.values()); }
    /**
     * Returns the mutable room-player index used for controller packet updates.
     * Callers must update entries immutably through {@link PlayerInfo} methods.
     */
    public Map<Integer, PlayerInfo> getRoomPlayersMap() { return roomPlayers; }

    /** Returns the player ID whose turn is active, or -1 when none is selected. */
    public int getActivePlayerId() { return activePlayerId; }
    /** Updates the active turn player ID. */
    public void setActivePlayerId(int activePlayerId) { this.activePlayerId = activePlayerId; }

    /** Returns a copy of the six displayed die values. */
    public int[] getDice() { return dice.clone(); }
    /**
     * Copies six die values into the state.
     * Zero means unrolled; values one through six are valid cast faces.
     */
    public void setDice(int[] newDice) { System.arraycopy(newDice, 0, this.dice, 0, 6); }

    /** Returns a copy of the six locked-die flags. */
    public boolean[] getLockedDice() { return lockedDice.clone(); }
    /** Toggles a lock only for a valid index containing an already cast die. */
    public void toggleLockDie(int index) {
        if (index >= 0 && index < 6 && dice[index] > 0) {
            lockedDice[index] = !lockedDice[index];
        }
    }
    /** Updates one lock flag if the index is within the six-die board. */
    public void setLockedDie(int index, boolean locked) {
        if (index >= 0 && index < 6) {
            lockedDice[index] = locked;
        }
    }

    /** Returns the score accumulated in the current turn. */
    public int getCurrentTurnScore() { return currentTurnScore; }
    /** Updates the score accumulated in the current turn. */
    public void setCurrentTurnScore(int currentTurnScore) { this.currentTurnScore = currentTurnScore; }

    /** Reports whether the most recent roll busted. */
    public boolean isLastRollBusted() { return lastRollBusted; }
    /** Stores whether the most recent roll busted. */
    public void setLastRollBusted(boolean lastRollBusted) { this.lastRollBusted = lastRollBusted; }

    /**
     * Builds the server wire mask in die-index order.
     * {@code 1} keeps/locks a die and {@code 0} rerolls or leaves it unlocked.
     */
    public String buildDiceMask() {
        StringBuilder sb = new StringBuilder(6);
        for (boolean locked : lockedDice) {
            sb.append(locked ? '1' : '0');
        }
        return sb.toString();
    }

    /** Reports whether every die is selected, which represents a hot-dice reset case. */
    public boolean areAllDiceLocked() {
        for (boolean locked : lockedDice) {
            if (!locked) {
                return false;
            }
        }
        return true;
    }

    /** Clears all lock selections without changing die values or turn score. */
    public void unlockAllDice() {
        Arrays.fill(this.lockedDice, false);
    }

    /**
     * Applies an explicit client state-machine transition.
     *
     * @throws IllegalStateException if the target is not permitted from the current state
     */
    public void transitionTo(PlayerState target) {
        if (!state.canTransition(target)) {
            throw new IllegalStateException("Invalid transition from " + state + " to " + target);
        }
        this.state = target;
    }
}
