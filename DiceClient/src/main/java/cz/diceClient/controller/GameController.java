package cz.diceClient.controller;

import cz.diceClient.Logger;
import cz.diceClient.model.*;
import cz.diceClient.network.*;
import cz.diceClient.protocol.Message;
import cz.diceClient.protocol.MessageProcessor;

import java.io.IOException;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

/** Coordinates user actions, game state, and the server protocol. */
public class GameController implements ServerConnection {
    private static final int RECONNECT_INTERVAL_SEC = 3;
    private static final int MAX_RECONNECT_ATTEMPTS = 20; // The server keeps sessions available for about 60 seconds.
    private static final int MAX_INVALID_MESSAGES = 3;
    private int invalidMessageCount = 0;

    private final NetworkClient network;
    private final GameState gameState;
    private final GameListener uiListener;
    private Logger logger;

    private String serverHost;
    private int serverPort;
    private int pendingRoomId = -1;
    private int pendingScoreLimit = 0;
    private int pendingCapacity = 0;
    private volatile boolean manualDisconnect = false;
    private ScheduledExecutorService reconnectExecutor;

    public GameController(GameListener uiListener, Logger logger) {
        this.uiListener = uiListener;
        this.gameState = new GameState();
        this.network = new NetworkClient(this, logger);
        this.logger = logger;
    }

    // =========================================================================
    // High-level actions called by the UI without exposing protocol details.
    // =========================================================================

    public synchronized void connectAndLogin(String host, int port, String username) {
        this.serverHost = host;
        this.serverPort = port;
        this.manualDisconnect = false;
        this.gameState.prepareLogin(username);
        this.invalidMessageCount = 0;
        logger.writeLogMessage("Starting login for player '" + username + "'", LogLevel.INFO);

        try {
            if (!network.isConnected()) {
                logger.writeLogMessage("Connecting to server " + host + ":" + port, LogLevel.INFO);
                network.connect(host, port);
            }
            network.send(MessageProcessor.createMessage("CONNECT_REQ", new String[]{username}));
        } catch (IOException e) {
            uiListener.onServerError(-1, "Could not connect to the server: " + e.getMessage());
            logger.writeLogMessage("Failed to connect to " + host + ":" + port + ": " + e.getMessage(), LogLevel.ERROR);
        }
    }

    public synchronized void createRoom(int capacity, int scoreLimit) {
        if (!requireState(PlayerState.LOBBY)) return;
        this.pendingScoreLimit = scoreLimit;
        this.pendingCapacity = capacity;
        logger.writeLogMessage("Requesting room creation (capacity " + capacity + ", score limit " + scoreLimit + ")", LogLevel.INFO);
        network.send(MessageProcessor.createMessage("CREATE_ROOM_REQ", new String[] { String.valueOf(capacity), String.valueOf(scoreLimit) }));
    }

    public synchronized void joinRoom(int roomId) {
        if (!requireState(PlayerState.LOBBY)) return;
        this.pendingRoomId = roomId;
        logger.writeLogMessage("Requesting to join room " + roomId, LogLevel.INFO);
        this.pendingScoreLimit = gameState.getAvailableRooms().stream()
                .filter(r -> r.roomId() == roomId)
                .mapToInt(RoomInfo::scoreLimit)
                .findFirst()
                .orElse(0);
        this.pendingCapacity = gameState.getAvailableRooms().stream()
                .filter(r -> r.roomId() == roomId)
                .mapToInt(RoomInfo::capacity)
                .findFirst()
                .orElse(0);
        network.send(MessageProcessor.createMessage("JOIN_ROOM_REQ", new String[] { String.valueOf(roomId) }));
    }

    public synchronized void leaveRoom() {
        if (!gameState.getState().isInRoom()) {
            uiListener.onInfoMessage("You are not in a room.");
            return;
        }
        network.send(MessageProcessor.createMessage("LEAVE_ROOM_REQ", new  String[] {}));
        logger.writeLogMessage("Requesting to leave room " + gameState.getRoomId(), LogLevel.INFO);
    }

    public synchronized void toggleDieSelection(int index) {
        if (!requireState(PlayerState.PLAYING_ACTIVE)) return;
        gameState.toggleLockDie(index);
        logger.writeLogMessage("Die " + (index + 1) + " selection changed", LogLevel.DEBUG);
        uiListener.onStateUpdated(gameState);
    }

    public synchronized void rollDice() {
        if (!requireState(PlayerState.PLAYING_ACTIVE)) return;
        String mask = gameState.buildDiceMask();
        network.send(MessageProcessor.createMessage("ROLL_DICE_REQ", new String[] { mask }));
        logger.writeLogMessage("Player " + gameState.getMyPlayerId() + " requested a dice roll", LogLevel.INFO);
    }

    public synchronized void bankAndEndTurn() {
        if (!requireState(PlayerState.PLAYING_ACTIVE)) return;
        String mask = gameState.buildDiceMask();
        network.send(MessageProcessor.createMessage("END_TURN_REQ",  new String[] { mask }));
        logger.writeLogMessage("Player " + gameState.getMyPlayerId() + " requested to bank and end the turn", LogLevel.INFO);
    }

    public synchronized void requestRoomList() {
        if (!requireState(PlayerState.LOBBY)) return;
        network.send(MessageProcessor.createMessage("LIST_ROOMS_REQ", new String[]{}));
    }

    public synchronized void disconnectCleanly() {
        logger.writeLogMessage("Disconnecting from server at user request", LogLevel.INFO);
        manualDisconnect = true;
        stopReconnectLoop();

        if (network.isConnected()) {
            // Ask the server to disconnect cleanly; DISCONNECT_OK or onDisconnected completes cleanup.
            network.send(MessageProcessor.createMessage("DISCONNECT_REQ", new String[]{}));
        } else {
            gameState.resetAll();
            uiListener.onStateUpdated(gameState);
        }
    }

    // =========================================================================
    // Events received from the network layer (NetworkClient).
    // =========================================================================

    @Override
    public synchronized void onConnected() {
        logger.writeLogMessage("Connected to server", LogLevel.INFO);
        stopReconnectLoop();
        if (gameState.getState() == PlayerState.RECONNECTING && gameState.getSessionKey() != null) {
            uiListener.onInfoMessage("Connection restored; requesting session recovery...");
            network.send(MessageProcessor.createMessage("RECONNECT_REQ", new String[] { String.valueOf(gameState.getMyPlayerId()), gameState.getSessionKey() }));
        } else {
            gameState.setState(PlayerState.CONNECTED);
            uiListener.onStateUpdated(gameState);
        }

        this.invalidMessageCount = 0;
    }

    @Override
    public synchronized void onMessageReceived(String rawLine) {
        Message msg = MessageProcessor.process(rawLine);
        if (msg == null) return;

        if ("PONG".equals(msg.type())) {
            network.pongReceived();
            return;
        }

        try {
            handleServerMessage(msg);
        } catch (NumberFormatException e) {
            handleProtocolViolation("Invalid number format in message " + msg.type());
        } catch (IndexOutOfBoundsException e) {
            handleProtocolViolation("Missing message parameters " + msg.type());
        } catch (IllegalStateException e) {
            handleProtocolViolation("Message " + msg.type() + " arrived in an invalid state: " + e.getMessage());
        }
    }

    @Override
    public synchronized void onDisconnected(String reason) {
        logger.writeLogMessage("Disconnected from server: " + reason, manualDisconnect ? LogLevel.INFO : LogLevel.WARNING);
        PlayerState current = gameState.getState();
        if (current == PlayerState.DISCONNECTED) return;

        // Automatically reconnect if the player was logged in and did not disconnect manually.
        if (!manualDisconnect && current != PlayerState.DISCONNECTED && current != PlayerState.CONNECTED) {
            if (current != PlayerState.RECONNECTING) {
                gameState.setState(PlayerState.RECONNECTING);
                logger.writeLogMessage("Connection lost; attempting automatic reconnection: " + reason, LogLevel.WARNING);
                uiListener.onInfoMessage("Connection lost (" + reason + "). Attempting to reconnect...");
                uiListener.onStateUpdated(gameState);
                startReconnectLoop();
            }
            return;
        }

        gameState.resetAll();
        uiListener.onInfoMessage("Disconnected: " + reason);
        uiListener.onStateUpdated(gameState);
    }

    // =========================================================================
    // Apply state-machine transitions based on messages from the server.
    // =========================================================================

    private void handleServerMessage(Message msg) {
        switch (msg.type()) {
            case "CONNECT_OK" -> {
                // Expected format: LOGIN_OK|<player_id>
                int playerId = Integer.parseInt(msg.arg(0));
                String sessionKey = msg.arg(1);

                gameState.initSession(playerId, sessionKey);
                logger.writeLogMessage("Player '" + gameState.getMyUsername() + "' logged in with ID " + playerId, LogLevel.INFO);
                uiListener.onInfoMessage("Logged in as " + gameState.getMyUsername() + " (ID " + playerId + ")");
                enterLobby();
            }

            case "CREATE_ROOM_OK" -> {
                // Expected format: CREATE_ROOM_OK|<room_id>
                int roomId = Integer.parseInt(msg.arg(0));
                logger.writeLogMessage("Room " + roomId + " created successfully", LogLevel.INFO);
                enterRoom(roomId, pendingScoreLimit, pendingCapacity);
            }

            case "LEAVE_ROOM_OK" -> {
                logger.writeLogMessage("Player left the room", LogLevel.INFO);
                gameState.resetRoomAndTurn();
                enterLobby();
            }

            case "LIST_ROOMS_RESP" -> {
                List<RoomInfo> rooms = parseRoomList(msg.arg(0));
                gameState.setAvailableRooms(rooms);
                uiListener.onInfoMessage("Loaded room list (" + rooms.size() + " rooms).");
                uiListener.onStateUpdated(gameState);
            }

            case "JOIN_ROOM_OK" -> {
                enterRoom(pendingRoomId, pendingScoreLimit, pendingCapacity);
            }

            case "START_GAME" -> {
                // StartGamePayload: activePlayerId | id0:username0,id1:username1,...
                int activeId = Integer.parseInt(msg.arg(0));
                parsePlayerDescriptions(msg.arg(1));

                gameState.resetTurn();
                gameState.setActivePlayerId(activeId);
                gameState.setState(activeId == gameState.getMyPlayerId()
                        ? PlayerState.PLAYING_ACTIVE
                        : PlayerState.PLAYING_PASSIVE);
                logger.writeLogMessage("Game started in room " + gameState.getRoomId() + "; active player ID is " + activeId, LogLevel.INFO);
                uiListener.onStateUpdated(gameState);
            }

            case "CHANGE_TURN" -> {
                // Format: CHANGE_TURN|<active_player_id>|<id0:score0,id1:score1,...>
                int nextActiveId = Integer.parseInt(msg.arg(0));
                parsePlayerScores(msg.arg(1));

                gameState.resetTurn();
                gameState.setActivePlayerId(nextActiveId);

                boolean isMyTurn = (nextActiveId == gameState.getMyPlayerId());
                gameState.setState(isMyTurn ? PlayerState.PLAYING_ACTIVE : PlayerState.PLAYING_PASSIVE);
                logger.writeLogMessage("Turn changed; active player ID is " + nextActiveId, LogLevel.INFO);
                uiListener.onStateUpdated(gameState);
            }

            case "ROLLED_DICE" -> {
                // Format: ROLLED_DICE|<player_id>|<d1,d2,d3,d4,d5,d6>|<total_turn_score>|<TRUE/FALSE>
                int rollerId = Integer.parseInt(msg.arg(0));
                int[] rolled = parseDiceArray(msg.arg(1));
                int turnScore = Integer.parseInt(msg.arg(2));
                boolean busted = "TRUE".equalsIgnoreCase(msg.arg(3));

                boolean wasHotDice = gameState.areAllDiceLocked();
                boolean isPassive = (rollerId != gameState.getMyPlayerId());

                gameState.setActivePlayerId(rollerId);
                gameState.setDice(rolled);
                gameState.setCurrentTurnScore(turnScore);
                gameState.setLastRollBusted(busted);
                logger.writeLogMessage("Player " + rollerId + " rolled dice; turn score is " + turnScore + (busted ? " (bust)" : ""), LogLevel.INFO);

                // Synchronize locked dice after another player's roll or a hot-dice roll.
                if (busted || wasHotDice || isPassive) {
                    gameState.unlockAllDice();
                }
                if (busted) {
                    for (int i = 0; i < 6; i++) gameState.setLockedDie(i, false);
                    PlayerInfo roller = gameState.getRoomPlayersMap().get(rollerId);
                    String rollerName = (roller != null) ? roller.username() : ("Player #" + rollerId);
                    uiListener.onRollBusted(rollerId, rollerName, rolled.clone());
                }
                uiListener.onStateUpdated(gameState);
            }

            case "PLAYER_STATUS" -> {
                // Format: PLAYER_STATUS|<player_id>|<SHORT_DISCONNECT/LONG_DISCONNECT/RECONNECTED>
                int id = Integer.parseInt(msg.arg(0));
                String status = msg.arg(1);
                logger.writeLogMessage("Player " + id + " status changed to " + status, LogLevel.INFO);
                PlayerInfo existing = gameState.getRoomPlayersMap().get(id);
                if (existing != null) {
                    PlayerInfo.ConnectionStatus connStatus = switch (status) {
                        case "SHORT_DISCONNECT" -> PlayerInfo.ConnectionStatus.TEMPORARILY_DISCONNECTED;
                        case "LONG_DISCONNECT" -> PlayerInfo.ConnectionStatus.PERMANENTLY_DISCONNECTED;
                        default -> PlayerInfo.ConnectionStatus.CONNECTED;
                    };
                    gameState.getRoomPlayersMap().put(id, existing.withStatus(connStatus));
                }
                uiListener.onInfoMessage("Player ID " + id + ": " + status);
                uiListener.onStateUpdated(gameState);
            }

            case "GAME_OVER" -> {
                // Format: GAME_OVER|<winner_id>|<scores...>
                int winnerId = Integer.parseInt(msg.arg(0));
                if (msg.args().length > 1 && !msg.arg(1).isBlank()) {
                    parsePlayerScores(msg.arg(1));
                }
                List<PlayerInfo> finalStandings = new ArrayList<>(gameState.getRoomPlayers());
                logger.writeLogMessage("Game over; winner is player " + winnerId, LogLevel.INFO);
                uiListener.onGameOver(winnerId, finalStandings);
                gameState.resetRoomAndTurn();
                enterLobby();
            }

            case "DISCONNECT_OK" -> {
                manualDisconnect = true;
                stopReconnectLoop();
                network.disconnect("Clean logout confirmed by the server");
                gameState.resetAll();
                uiListener.onInfoMessage("Logged out successfully.");
                uiListener.onStateUpdated(gameState);
            }

            case "RECONNECT_OK" -> {
                // ReconnectOkPayload: roomId | gameStateRecovery
                stopReconnectLoop();
                logger.writeLogMessage("Server session recovery completed", LogLevel.INFO);

                if (gameState.getRoomId() <= 0 || msg.args().length < 3) {
                    // The player was in the lobby when the connection was lost.
                    gameState.resetRoomAndTurn();
                    enterLobby();
                } else {
                    applyGameStateRecovery(msg);
                    uiListener.onStateUpdated(gameState);
                }
                uiListener.onInfoMessage("Reconnected successfully.");
            }

            case "ERROR" -> {
                int code = Integer.parseInt(msg.arg(0));
                String text = msg.arg(1);
                logger.writeLogMessage("Server error " + code + ": " + text, LogLevel.ERROR);
                uiListener.onServerError(code, text);
            }

            default -> {
                handleProtocolViolation("Unknown message from server: " + msg.type());

            }
        }
    }

    // =========================================================================
    // Helpers and the automatic reconnect loop.
    // =========================================================================

    private void enterRoom(int roomId, int scoreLimit, int capacity) {
        gameState.setRoomId(roomId);
        gameState.setScoreLimit(scoreLimit);
        gameState.setCapacity(capacity);
        gameState.getRoomPlayersMap().clear();

        int myId = gameState.getMyPlayerId();
        gameState.getRoomPlayersMap().put(myId, new PlayerInfo(myId, gameState.getMyUsername(), 0, true));

        gameState.setState(PlayerState.WAITING_IN_ROOM);
        logger.writeLogMessage("Entered room " + roomId + " (capacity " + capacity + ", score limit " + scoreLimit + ")", LogLevel.INFO);
        uiListener.onInfoMessage("Joined room #" + roomId);
        uiListener.onStateUpdated(gameState);
    }

    private void enterLobby() {
        gameState.clearAvailableRooms();
        gameState.setState(PlayerState.LOBBY);
        requestRoomList();
    }

    private void startReconnectLoop() {
        stopReconnectLoop();
        reconnectExecutor = Executors.newSingleThreadScheduledExecutor(r -> {
            Thread t = new Thread(r, "Reconnect-Thread");
            t.setDaemon(true);
            return t;
        });

        final int[] attempts = {0};
        reconnectExecutor.scheduleAtFixedRate(() -> {
            if (manualDisconnect || gameState.getState() != PlayerState.RECONNECTING) {
                stopReconnectLoop();
                return;
            }
            if (++attempts[0] > MAX_RECONNECT_ATTEMPTS) {
                stopReconnectLoop();
                synchronized (this) {
                    gameState.resetAll();
                    logger.writeLogMessage("Automatic reconnection timed out; session was reset", LogLevel.ERROR);
                    uiListener.onServerError(-1, "Could not restore the connection before the timeout.");
                    uiListener.onStateUpdated(gameState);
                }
                return;
            }
            try {
                network.connect(serverHost, serverPort);
            } catch (IOException ignored) {
                // The next attempt will run after RECONNECT_INTERVAL_SEC.
            }
        }, RECONNECT_INTERVAL_SEC, RECONNECT_INTERVAL_SEC, TimeUnit.SECONDS);
    }

    private void stopReconnectLoop() {
        if (reconnectExecutor != null) {
            reconnectExecutor.shutdownNow();
            reconnectExecutor = null;
        }
    }

    private boolean requireState(PlayerState expected) {
        if (gameState.getState() != expected) {
            logger.writeLogMessage("Action rejected in player state " + gameState.getState() + "; expected " + expected, LogLevel.WARNING);
            uiListener.onServerError(-1, "This action is not allowed in state " + gameState.getState());
            return false;
        }
        return true;
    }

    private int[] parseDiceArray(String csv) {
        String[] parts = csv.split(",");
        int[] result = new int[6];
        for (int i = 0; i < Math.min(6, parts.length); i++) {
            int dieValue = Integer.parseInt(parts[i].trim());
            if (dieValue < 1 || dieValue > 6) {
                throw new IllegalStateException("Die value out of bounds 1-6: " + dieValue);
            }

            result[i] = dieValue;
        }
        return result;
    }

    private List<RoomInfo> parseRoomList(String csv) {
        List<RoomInfo> result = new ArrayList<>();
        if (csv == null || csv.isBlank()) {
            return result;
        }
        for (String entry : csv.split(",")) {
            String[] parts = entry.split(":");
            if (parts.length >= 4) {
                int id = Integer.parseInt(parts[0].trim());
                int count = Integer.parseInt(parts[3].trim());
                int cap = Integer.parseInt(parts[1].trim());
                int limit = Integer.parseInt(parts[2].trim());
                boolean playing = parts.length > 4 && ("1".equals(parts[4].trim()) || "TRUE".equalsIgnoreCase(parts[4].trim()));
                result.add(new RoomInfo(id, cap, count, limit, playing));
            }
        }
        return result;
    }

    private void parsePlayerScores(String csv) {
        if (csv == null || csv.isBlank()) return;
        for (String entry : csv.split(",")) {
            String[] pair = entry.split(":");
            if (pair.length >= 2) {
                int id = Integer.parseInt(pair[0].trim());
                int score = Integer.parseInt(pair[1].trim());
                PlayerInfo existing = gameState.getRoomPlayersMap().get(id);
                if (existing != null) {
                    gameState.getRoomPlayersMap().put(id, existing.withScore(score));
                } else {
                    gameState.getRoomPlayersMap().put(id, new PlayerInfo(id, "Player " + id, score, true));
                }
            }
        }
    }

    private void parsePlayerDescriptions(String csv) {
        if (csv == null || csv.isBlank()) return;
        for (String entry : csv.split(",")) {
            String[] pair = entry.split(":");
            if (pair.length >= 2) {
                int id = Integer.parseInt(pair[0].trim());
                String name = pair[1].trim();
                PlayerInfo existing = gameState.getRoomPlayersMap().get(id);
                int score = existing != null ? existing.totalScore() : 0;
                gameState.getRoomPlayersMap().put(id, new PlayerInfo(id, name, score, true));
            }
        }
    }

    private void parseDiceStates(String csv) {
        String[] states = csv.split(",");
        for (int i = 0; i < Math.min(6, states.length); i++) {
            String s = states[i].trim();
            // A die is locked or set aside when its state is not "0".
            boolean locked = !"0".equals(s);
            gameState.setLockedDie(i, locked);
        }
    }

    private void applyGameStateRecovery(Message msg) {
        // Example format: scoreLimit|activePlayerId|id:score,...|roundScore|die1_val,die2_val,...|die1_state,die2_state,...
        // 0: scoreLimit, 2: activePlayerId, 3: id:score,...,
        // 4: roundScore, 5: die1_val,..., 6: die1_state,...
        int scoreLimit = Integer.parseInt(msg.arg(0));
        int activeId = Integer.parseInt(msg.arg(1));

        gameState.setScoreLimit(scoreLimit);
        gameState.resetTurn();
        gameState.setActivePlayerId(activeId);

        // Ensure the local player and username are present in the player map.
        int myId = gameState.getMyPlayerId();
        gameState.getRoomPlayersMap().putIfAbsent(
                myId,
                new PlayerInfo(myId, gameState.getMyUsername(), 0, true)
        );

        // Update existing player scores while preserving usernames. Add a placeholder
        // username for any player who is missing from the map.
        if (msg.args().length > 3 && !msg.arg(2).isBlank()) {
            parsePlayerScores(msg.arg(2));
        }

        if (msg.args().length > 3 && !msg.arg(3).isBlank()) {
            gameState.setCurrentTurnScore(Integer.parseInt(msg.arg(3)));
        }

        if (msg.args().length > 4 && !msg.arg(4).isBlank()) {
            gameState.setDice(parseDiceArray(msg.arg(4)));
        }

        if (msg.args().length > 5 && !msg.arg(5).isBlank()) {
            parseDiceStates(msg.arg(5));
        }

        if (activeId < 0) {
            gameState.setState(PlayerState.WAITING_IN_ROOM);
        } else if (activeId == myId) {
            gameState.setState(PlayerState.PLAYING_ACTIVE);
        } else {
            gameState.setState(PlayerState.PLAYING_PASSIVE);
        }
    }

    private synchronized void handleProtocolViolation(String reason) {
        invalidMessageCount++;
        logger.writeLogMessage("Invalid server message (" + invalidMessageCount + "/" + MAX_INVALID_MESSAGES + "): " + reason, LogLevel.ERROR);
        if (invalidMessageCount < MAX_INVALID_MESSAGES) {
            uiListener.onServerError(-1, "Invalid message (" + invalidMessageCount + "/" + MAX_INVALID_MESSAGES + "): " + reason);
            return;
        }

        invalidMessageCount = 0;
        manualDisconnect = true;
        stopReconnectLoop();

        network.disconnect("Invalid data from server: " + reason);
        gameState.resetAll();

        uiListener.onServerError(-1, "Closed connection – " + reason);
        uiListener.onStateUpdated(gameState);
    }
}
