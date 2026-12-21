package cz.diceClient.model;

import java.util.*;

/** Mutable snapshot of the client's session, room, players, and current turn. */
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

    public PlayerState getState() {
        return state;
    }

    public void setState(PlayerState state) {
        this.state = state;
    }

    public List<RoomInfo> getAvailableRooms() {
        return Collections.unmodifiableList(availableRooms);
    }

    public void setAvailableRooms(List<RoomInfo> rooms) {
        this.availableRooms.clear();
        if (rooms != null) {
            this.availableRooms.addAll(rooms);
        }
    }

    public void prepareLogin(String username) {
        this.myPlayerId = -1;
        this.myUsername = username;
        this.sessionKey = null;
    }

    public void initSession(int playerId, String reconnectKey) {
        this.myPlayerId = playerId;
        this.sessionKey = reconnectKey;
    }

    public void resetTurn() {
        this.activePlayerId = -1;
        Arrays.fill(this.dice, 0);
        Arrays.fill(this.lockedDice, false);
        this.currentTurnScore = 0;
        this.lastRollBusted = false;
    }

    public void resetRoomAndTurn() {
        this.roomId = -1;
        this.scoreLimit = 0;
        this.capacity = 0;
        this.roomPlayers.clear();
        resetTurn();
    }

    public void clearAvailableRooms() {
        this.availableRooms.clear();
    }

    public void resetAll() {
        this.myPlayerId = -1;
        this.myUsername = null;
        this.sessionKey = null;
        resetRoomAndTurn();
        this.state = PlayerState.DISCONNECTED;
        this.availableRooms.clear();
    }

    public int getMyPlayerId() { return myPlayerId; }
    public void setMyPlayerId(int myPlayerId) { this.myPlayerId = myPlayerId; }
    public String getMyUsername() { return myUsername; }
    public String getSessionKey() { return sessionKey; }
    public PlayerInfo getSelf() {
        return roomPlayers.get(myPlayerId);
    }

    public int getRoomId() { return roomId; }
    public void setRoomId(int roomId) { this.roomId = roomId; }

    public int getScoreLimit() { return scoreLimit; }
    public void setScoreLimit(int scoreLimit) { this.scoreLimit = scoreLimit; }

    public int getCapacity() {
        return capacity;
    }
    public void setCapacity(int capacity) { this.capacity = capacity; }

    public Collection<PlayerInfo> getRoomPlayers() { return Collections.unmodifiableCollection(roomPlayers.values()); }
    public Map<Integer, PlayerInfo> getRoomPlayersMap() { return roomPlayers; }

    public int getActivePlayerId() { return activePlayerId; }
    public void setActivePlayerId(int activePlayerId) { this.activePlayerId = activePlayerId; }

    public int[] getDice() { return dice.clone(); }
    public void setDice(int[] newDice) { System.arraycopy(newDice, 0, this.dice, 0, 6); }

    public boolean[] getLockedDice() { return lockedDice.clone(); }
    public void toggleLockDie(int index) {
        if (index >= 0 && index < 6 && dice[index] > 0) {
            lockedDice[index] = !lockedDice[index];
        }
    }
    public void setLockedDie(int index, boolean locked) {
        if (index >= 0 && index < 6) {
            lockedDice[index] = locked;
        }
    }

    public int getCurrentTurnScore() { return currentTurnScore; }
    public void setCurrentTurnScore(int currentTurnScore) { this.currentTurnScore = currentTurnScore; }

    public boolean isLastRollBusted() { return lastRollBusted; }
    public void setLastRollBusted(boolean lastRollBusted) { this.lastRollBusted = lastRollBusted; }

    public String buildDiceMask() {
        StringBuilder sb = new StringBuilder(6);
        for (boolean locked : lockedDice) {
            sb.append(locked ? '1' : '0');
        }
        return sb.toString();
    }

    public boolean areAllDiceLocked() {
        for (boolean locked : lockedDice) {
            if (!locked) {
                return false;
            }
        }
        return true;
    }

    public void unlockAllDice() {
        Arrays.fill(this.lockedDice, false);
    }

    public void transitionTo(PlayerState target) {
        if (!state.canTransition(target)) {
            throw new IllegalStateException("Invalid transition from " + state + " to " + target);
        }
        this.state = target;
    }
}
