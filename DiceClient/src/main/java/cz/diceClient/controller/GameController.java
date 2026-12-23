package cz.diceClient.controller;

import cz.diceClient.Logger;
import cz.diceClient.model.*;
import cz.diceClient.network.*;
import cz.diceClient.protocol.Message;
import cz.diceClient.protocol.MessageProcessor;

import java.io.IOException;
import java.util.*;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

/** Coordinates user actions, game state, and the server protocol. */
public class GameController implements ServerConnection {
    private static final int RECONNECT_INTERVAL_SEC = 3;
    private static final int MAX_RECONNECT_ATTEMPTS = 20; // The server keeps sessions available for about 60 seconds.
    private static final int MAX_INVALID_MESSAGES = 3;
    private static final int DICE_COUNT = 6;
    private static final int MAX_DIE_STATE = 1;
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

    private volatile boolean awaitingReconnect = false;
    private boolean disconnectHandled = false;

    /**
     * Creates the protocol controller and its backing network and state objects.
     *
     * @param uiListener UI callback implementation
     * @param logger shared file logger
     */
    public GameController(GameListener uiListener, Logger logger) {
        this.uiListener = uiListener;
        this.gameState = new GameState();
        this.network = new NetworkClient(this, logger);
        this.logger = logger;
    }

    // =========================================================================
    // High-level actions called by the UI without exposing protocol details.
    // =========================================================================

    /**
     * Starts or reuses the network connection and sends the login request.
     * Login/username parsing and server validation remain separate concerns.
     */
    public synchronized void connectAndLogin(String host, int port, String username) {
        this.serverHost = host;
        this.serverPort = port;
        this.manualDisconnect = false;
        this.awaitingReconnect = false;
        this.disconnectHandled = false;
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

    /** Validates the lobby state and requests room creation with the supplied settings. */
    public synchronized void createRoom(int capacity, int scoreLimit) {
        if (!requireState(PlayerState.LOBBY)) return;
        this.pendingScoreLimit = scoreLimit;
        this.pendingCapacity = capacity;
        logger.writeLogMessage("Requesting room creation (capacity " + capacity + ", score limit " + scoreLimit + ")", LogLevel.INFO);
        network.send(MessageProcessor.createMessage("CREATE_ROOM_REQ", new String[] { String.valueOf(capacity), String.valueOf(scoreLimit) }));
    }

    /** Stores lobby room metadata and requests entry into the selected room. */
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

    /** Requests a room leave if the client currently belongs to a room. */
    public synchronized void leaveRoom() {
        if (!gameState.getState().isInRoom()) {
            uiListener.onInfoMessage("You are not in a room.");
            return;
        }
        network.send(MessageProcessor.createMessage("LEAVE_ROOM_REQ", new  String[] {}));
        logger.writeLogMessage("Requesting to leave room " + gameState.getRoomId(), LogLevel.INFO);
    }

    /** Toggles one rolled die for the active player and updates the UI immediately. */
    public synchronized void toggleDieSelection(int index) {
        if (!requireState(PlayerState.PLAYING_ACTIVE)) return;
        gameState.toggleLockDie(index);
        logger.writeLogMessage("Die " + (index + 1) + " selection changed", LogLevel.DEBUG);
        uiListener.onStateUpdated(gameState);
    }

    /** Sends the current six-character lock/roll mask to the server. */
    public synchronized void rollDice() {
        if (!requireState(PlayerState.PLAYING_ACTIVE)) return;
        String mask = gameState.buildDiceMask();
        network.send(MessageProcessor.createMessage("ROLL_DICE_REQ", new String[] { mask }));
        logger.writeLogMessage("Player " + gameState.getMyPlayerId() + " requested a dice roll", LogLevel.INFO);
    }

    /** Sends the selected lock mask to bank points and end the active player's turn. */
    public synchronized void bankAndEndTurn() {
        if (!requireState(PlayerState.PLAYING_ACTIVE)) return;
        String mask = gameState.buildDiceMask();
        network.send(MessageProcessor.createMessage("END_TURN_REQ",  new String[] { mask }));
        logger.writeLogMessage("Player " + gameState.getMyPlayerId() + " requested to bank and end the turn", LogLevel.INFO);
    }

    /** Requests a refreshed lobby room list. */
    public synchronized void requestRoomList() {
        if (!requireState(PlayerState.LOBBY)) return;
        network.send(MessageProcessor.createMessage("LIST_ROOMS_REQ", new String[]{}));
    }

    /**
     * Disconnects cleanly without starting automatic reconnection.
     * The server confirmation or socket callback completes local cleanup.
     */
    public synchronized void disconnectCleanly() {
        logger.writeLogMessage("Disconnecting from server at user request", LogLevel.INFO);
        manualDisconnect = true;
        awaitingReconnect = false;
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

    /** Handles a successful TCP connection and decides whether to recover or send a new login. */
    @Override
    public synchronized void onConnected() {
        disconnectHandled = false;
        logger.writeLogMessage("Connected to server", LogLevel.INFO);
        stopReconnectLoop();
        if (gameState.getState() == PlayerState.RECONNECTING
                && gameState.getMyPlayerId() >= 0
                && gameState.getSessionKey() != null
                && !gameState.getSessionKey().isBlank()) {
            uiListener.onInfoMessage("Connection restored; requesting session recovery...");
            awaitingReconnect = true;
            network.send(MessageProcessor.createMessage(
                    "RECONNECT_REQ",
                    new String[]{String.valueOf(gameState.getMyPlayerId()), gameState.getSessionKey()}
            ));
        } else {
            awaitingReconnect = false;
            gameState.setState(PlayerState.CONNECTED);
            uiListener.onStateUpdated(gameState);
        }

        this.invalidMessageCount = 0;
    }

    /** Decodes and dispatches one server frame; malformed numeric or state-dependent frames are counted. */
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

    /** Starts session recovery unless the disconnect is manual or no usable session key exists. */
    @Override
    public synchronized void onDisconnected(String reason) {
        awaitingReconnect = false;

        if (disconnectHandled) {
            logger.writeLogMessage("Ignoring duplicate disconnect callback: " + reason, LogLevel.DEBUG);
            return;
        }

        logger.writeLogMessage("Disconnected from server: " + reason, manualDisconnect ? LogLevel.INFO : LogLevel.WARNING);
        PlayerState current = gameState.getState();
        if (current == PlayerState.DISCONNECTED) return;

        boolean hasValidSession = gameState.getMyPlayerId() >= 0
                && gameState.getSessionKey() != null
                && !gameState.getSessionKey().isBlank();

        // Automatically reconnect only if the player was logged in with a valid session
        // and did not disconnect manually.
        if (!manualDisconnect && hasValidSession && current != PlayerState.CONNECTED) {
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
                // Expected format: CONNECT_OK|<player_id>|<session_key>
                requireServerState(PlayerState.CONNECTED);

                if (msg.args().length != 2) {
                    handleProtocolViolation("Invalid parameter count in CONNECT_OK: expected 2, got " + msg.args().length);
                    return;
                }

                int playerId = Integer.parseInt(msg.arg(0));
                String sessionKey = msg.arg(1);
                awaitingReconnect = false;

                if (playerId < 0 || sessionKey.isEmpty()) {
                    handleProtocolViolation("Invalid login message in CONNECT_OK: " + playerId + "|" + sessionKey);
                    return;
                }

                gameState.initSession(playerId, sessionKey);
                logger.writeLogMessage("Player '" + gameState.getMyUsername() + "' logged in with ID " + playerId, LogLevel.INFO);
                uiListener.onInfoMessage("Logged in as " + gameState.getMyUsername() + " (ID " + playerId + ")");
                enterLobby();
            }

            case "CREATE_ROOM_OK" -> {
                // Expected format: CREATE_ROOM_OK|<room_id>
                requireServerState(PlayerState.LOBBY);

                if (msg.args().length != 1) {
                    handleProtocolViolation("Invalid parameter count in CREATE_ROOM_OK: expected 1, got " + msg.args().length);
                    return;
                }

                int roomId = Integer.parseInt(msg.arg(0));
                if (roomId < 0) {
                    handleProtocolViolation("Invalid room ID in CREATE_ROOM_OK: " + roomId);
                    return;
                }
                logger.writeLogMessage("Room " + roomId + " created successfully", LogLevel.INFO);
                enterRoom(roomId, pendingScoreLimit, pendingCapacity);
            }

            case "LEAVE_ROOM_OK" -> {
                if (!gameState.getState().isInRoom()) {
                    handleProtocolViolation("Player is in no room they could leave.");
                    return;
                }
                logger.writeLogMessage("Player left the room", LogLevel.INFO);
                gameState.resetRoomAndTurn();
                enterLobby();
            }

            case "LIST_ROOMS_RESP" -> {
                requireServerState(PlayerState.LOBBY);
                List<RoomInfo> rooms = parseRoomList(msg.arg(0));
                gameState.setAvailableRooms(rooms);
                uiListener.onInfoMessage("Loaded room list (" + rooms.size() + " rooms).");
                uiListener.onStateUpdated(gameState);
            }

            case "JOIN_ROOM_OK" -> {
                requireServerState(PlayerState.LOBBY);
                if (pendingRoomId < 0) {
                    handleProtocolViolation("Invalid pending room ID in JOIN_ROOM_OKE: " + pendingRoomId);
                    return;
                }
                enterRoom(pendingRoomId, pendingScoreLimit, pendingCapacity);
            }

            case "START_GAME" -> {
                requireServerState(PlayerState.WAITING_IN_ROOM);
                // StartGamePayload: activePlayerId | id0:username0,id1:username1,...
                if (msg.args().length != 2) {
                    handleProtocolViolation("Invalid parameter count in START_GAME: expected 2, got " + msg.args().length);
                    return;
                }

                int activeId = Integer.parseInt(msg.arg(0));
                if (activeId < 0) {
                    handleProtocolViolation("Invalid active player ID in START_GAME: " + activeId);
                    return;
                }

                Map<Integer, String> parsedPlayers = parseValidatedPlayerDescriptions(msg.arg(1));
                if (parsedPlayers == null || parsedPlayers.isEmpty()) {
                    handleProtocolViolation("Invalid player list in START_GAME: " + msg.arg(1));
                    return;
                }
                if (!parsedPlayers.containsKey(activeId)) {
                    handleProtocolViolation("Active player ID " + activeId + " is missing from START_GAME player list.");
                    return;
                }

                for (Map.Entry<Integer, String> entry : parsedPlayers.entrySet()) {
                    int id = entry.getKey();
                    PlayerInfo existing = gameState.getRoomPlayersMap().get(id);
                    int score = existing != null ? existing.totalScore() : 0;
                    gameState.getRoomPlayersMap().put(id, new PlayerInfo(id, entry.getValue(), score, true));
                }

                PlayerState targetState = (activeId == gameState.getMyPlayerId()
                        ? PlayerState.PLAYING_ACTIVE
                        : PlayerState.PLAYING_PASSIVE);
                gameState.transitionTo(targetState);

                gameState.resetTurn();
                gameState.setActivePlayerId(activeId);

                logger.writeLogMessage("Game started in room " + gameState.getRoomId() + "; active player ID is " + activeId, LogLevel.INFO);
                uiListener.onStateUpdated(gameState);
            }

            case "CHANGE_TURN" -> {
                requireServerState(PlayerState.PLAYING_ACTIVE, PlayerState.PLAYING_PASSIVE);
                // Format: CHANGE_TURN|<active_player_id>|<id0:score0,id1:score1,...>

                if (msg.args().length != 2) {
                    handleProtocolViolation("Invalid parameter count in CHANGE_TURN: expected 2, got " + msg.args().length);
                    return;
                }

                int nextActiveId = Integer.parseInt(msg.arg(0));
                Set<Integer> scoreIds = validatePlayerScores(msg.arg(1));
                if (scoreIds == null || nextActiveId < 0 || !scoreIds.contains(nextActiveId)) {
                    handleProtocolViolation("Invalid active player ID or scores in CHANGE_TURN.");
                    return;
                }

                parsePlayerScores(msg.arg(1));
                gameState.resetTurn();
                gameState.setActivePlayerId(nextActiveId);

                boolean isMyTurn = (nextActiveId == gameState.getMyPlayerId());
                PlayerState targetState = (isMyTurn ? PlayerState.PLAYING_ACTIVE : PlayerState.PLAYING_PASSIVE);
                gameState.transitionTo(targetState);
                logger.writeLogMessage("Turn changed; active player ID is " + nextActiveId, LogLevel.INFO);
                uiListener.onStateUpdated(gameState);
            }

            case "PLAYER_STATUS" -> {
                if (!gameState.getState().isInRoom()) {
                    throw new IllegalStateException("expected to be in a room, current state is " + gameState.getState());
                }

                // Format: PLAYER_STATUS|<player_id>|<SHORT_DISCONNECT/LONG_DISCONNECT/RECONNECTED>
                if (msg.args().length != 2) {
                    handleProtocolViolation("Invalid parameter count in PLAYER_STATUS: expected 2, got " + msg.args().length);
                    return;
                }

                int id = Integer.parseInt(msg.arg(0));
                if (id < 0) {
                    handleProtocolViolation("Negative player ID in PLAYER_STATUS: " + id);
                    return;
                }

                String status = msg.arg(1).trim();
                PlayerInfo.ConnectionStatus connStatus = switch (status) {
                    case "SHORT_DISCONNECT" -> PlayerInfo.ConnectionStatus.TEMPORARILY_DISCONNECTED;
                    case "LONG_DISCONNECT" -> PlayerInfo.ConnectionStatus.PERMANENTLY_DISCONNECTED;
                    case "RECONNECTED" -> PlayerInfo.ConnectionStatus.CONNECTED;
                    default -> null;
                };
                if (connStatus == null) {
                    handleProtocolViolation("Unknown status in PLAYER_STATUS: " + status);
                    return;
                }

                PlayerInfo existing = gameState.getRoomPlayersMap().get(id);
                // In WAITING_IN_ROOM, roomPlayersMap only contains the local player until START_GAME arrives.
                if (existing == null && (gameState.getState() == PlayerState.PLAYING_ACTIVE
                        || gameState.getState() == PlayerState.PLAYING_PASSIVE)) {
                    handleProtocolViolation("Unknown player ID in PLAYER_STATUS: " + id);
                    return;
                }

                if (existing != null) {
                    gameState.getRoomPlayersMap().put(id, existing.withStatus(connStatus));
                }
                logger.writeLogMessage("Player " + id + " status changed to " + status, LogLevel.INFO);
                uiListener.onInfoMessage("Player ID " + id + ": " + status);
                uiListener.onStateUpdated(gameState);
            }

            case "GAME_OVER" -> {
                requireServerState(PlayerState.PLAYING_ACTIVE, PlayerState.PLAYING_PASSIVE);
                // Format: GAME_OVER|<winner_id>|<scores...>
                if (msg.args().length != 2) {
                    handleProtocolViolation("Invalid parameter count in GAME_OVER: expected 2, got " + msg.args().length);
                    return;
                }

                int winnerId = Integer.parseInt(msg.arg(0));
                if (winnerId < 0 || !gameState.getRoomPlayersMap().containsKey(winnerId)) {
                    handleProtocolViolation("Invalid or unknown winner ID in GAME_OVER: " + winnerId);
                    return;
                }

                if (!msg.arg(1).isBlank()) {
                    Set<Integer> scoreIds = validatePlayerScores(msg.arg(1));
                    if (scoreIds == null || !scoreIds.contains(winnerId)) {
                        handleProtocolViolation("Invalid scores or winner mismatch in GAME_OVER: " + msg.arg(1));
                        return;
                    }
                    parsePlayerScores(msg.arg(1));
                }

                List<PlayerInfo> finalStandings = new ArrayList<>(gameState.getRoomPlayers());
                logger.writeLogMessage("Game over; winner is player " + winnerId, LogLevel.INFO);
                uiListener.onGameOver(winnerId, finalStandings);
                gameState.resetRoomAndTurn();
                enterLobby();
            }

            case "ROLLED_DICE" -> {
                // Format: ROLLED_DICE|<player_id>|<d1,d2,d3,d4,d5,d6>|<total_turn_score>|<TRUE/FALSE>
                if (!gameState.getState().isPlaying()) {
                    handleProtocolViolation("Player is currently not casting and has no opponent casting.");
                    return;
                }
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

            case "DISCONNECT_OK" -> {
                closeConnectionWithoutCallback("Clean logout confirmed by the server");
                gameState.resetAll();
                uiListener.onInfoMessage("Logged out successfully.");
                uiListener.onStateUpdated(gameState);
            }

            case "RECONNECT_OK" -> {
                // Expected format: scoreLimit|activePlayerId|id:score,...|roundScore|diceValues|diceStates
                // Outside an active game (lobby or waiting room), the server sends: |||0||
                if (!awaitingReconnect) {
                    String reason = "Protocol error: unexpected RECONNECT_OK";
                    logger.writeLogMessage(
                            "Unexpected RECONNECT_OK received while no reconnect was in progress.",
                            LogLevel.WARNING
                    );
                    closeConnectionWithoutCallback(reason);
                    gameState.resetAll();
                    uiListener.onStateUpdated(gameState);
                    uiListener.onServerError(-1, reason);
                } else {
                    awaitingReconnect = false;

                    if (!applyGameStateRecovery(msg)) {
                        String reason = "Protocol error: invalid RECONNECT_OK payload";
                        logger.writeLogMessage(
                                "Invalid RECONNECT_OK payload received: " + String.join("|", msg.args()),
                                LogLevel.ERROR
                        );
                        closeConnectionWithoutCallback(reason);
                        gameState.resetAll();
                        uiListener.onStateUpdated(gameState);
                        uiListener.onServerError(-1, reason);
                    } else {
                        stopReconnectLoop();
                        logger.writeLogMessage("Server session recovery completed.", LogLevel.INFO);

                        if (gameState.getState() == PlayerState.LOBBY) {
                            enterLobby();
                        } else {
                            uiListener.onStateUpdated(gameState);
                        }
                        uiListener.onInfoMessage("Reconnected successfully.");
                    }
                }
            }

            case "ERROR" -> {
                int code = -1;
                if (msg.args().length > 0 && !msg.arg(0).isBlank()) {
                    try {
                        code = Integer.parseInt(msg.arg(0).trim());
                    } catch (NumberFormatException ignored) {
                        // Leave code as -1 if the server sends a malformed error code.
                    }
                }
                String text = (msg.args().length > 1) ? msg.arg(1) : "Unknown server error";
                logger.writeLogMessage("Server error " + code + ": " + text, LogLevel.ERROR);

                // 1. Mark disconnect as handled and close the socket without triggering auto-reconnect.
                closeConnectionWithoutCallback(text);

                // 2. Clear session/room/turn data and return to the manual-connect state.
                gameState.resetRoomAndTurn();
                gameState.setMyPlayerId(-1);
                gameState.setState(PlayerState.CONNECTED);

                // 3. Switch the window first, then show the error dialog over it.
                uiListener.onStateUpdated(gameState);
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
        // Entering a room creates a single local player entry; START_GAME replaces/adds the full roster.
        gameState.setRoomId(roomId);
        gameState.setScoreLimit(scoreLimit);
        gameState.setCapacity(capacity);
        gameState.getRoomPlayersMap().clear();

        int myId = gameState.getMyPlayerId();
        gameState.getRoomPlayersMap().put(myId, new PlayerInfo(myId, gameState.getMyUsername(), 0, true));

        gameState.transitionTo(PlayerState.WAITING_IN_ROOM);
        logger.writeLogMessage("Entered room " + roomId + " (capacity " + capacity + ", score limit " + scoreLimit + ")", LogLevel.INFO);
        uiListener.onInfoMessage("Joined room #" + roomId);
        uiListener.onStateUpdated(gameState);
    }

    private void enterLobby() {
        gameState.clearAvailableRooms();
        gameState.transitionTo(PlayerState.LOBBY);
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
        // Stop and discard the executor so a later reconnect attempt starts with a fresh counter.
        if (reconnectExecutor != null) {
            reconnectExecutor.shutdownNow();
            reconnectExecutor = null;
        }
    }

    /**
     * Enforces a single allowed UI action state before sending a user request.
     * The server is still responsible for validating protocol state after the request arrives.
     */
    private boolean requireState(PlayerState expected) {
        if (gameState.getState() != expected) {
            logger.writeLogMessage("Action rejected in player state " + gameState.getState() + "; expected " + expected, LogLevel.WARNING);
            uiListener.onServerError(-1, "This action is not allowed in state " + gameState.getState());
            return false;
        }
        return true;
    }

    /**
     * Parses a normal rolled-dice response.
     * This format requires cast values in the range 1-6 and is not used for recovery zeros.
     */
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

    /** Converts comma-separated room summaries into immutable lobby records. */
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

    /**
     * Applies ID-to-score entries received during turn changes and reconnect recovery.
     * Unknown players are created with a generic name until a full player description arrives.
     */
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

    /** Applies ID-to-username entries to the room player map, preserving existing scores. */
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

    /**
     * Restores lock selections from a comma-separated reconnect payload.
     * The protocol uses {@code 0} for unlocked and any nonzero value for locked.
     */
    private void parseDiceStates(String csv) {
        String[] states = csv.split(",");
        for (int i = 0; i < Math.min(6, states.length); i++) {
            String s = states[i].trim();
            // A die is locked or set aside when its state is not "0".
            boolean locked = !"0".equals(s);
            gameState.setLockedDie(i, locked);
        }
    }

    private boolean applyGameStateRecovery(Message msg) {
        // Expected format: scoreLimit|activePlayerId|id:score,...|roundScore|die1_val,...|die1_state,...
        // Indices:
        //   0: scoreLimit
        //   1: activePlayerId (-1 when waiting in room)
        //   2: id:score,...
        //   3: roundScore
        //   4: die1_val,...,die6_val
        //   5: die1_state,...,die6_state
        if (isOutsideGamePayload(msg)) {
            gameState.resetTurn();
            if (gameState.getRoomId() > 0) {
                int myId = gameState.getMyPlayerId();
                gameState.getRoomPlayersMap().putIfAbsent(
                        myId,
                        new PlayerInfo(myId, gameState.getMyUsername(), 0, true)
                );
                gameState.setState(PlayerState.WAITING_IN_ROOM);
            } else {
                gameState.resetRoomAndTurn();
                gameState.setState(PlayerState.LOBBY);
            }
            return true;
        }

        // Reject non-empty game recovery state if the client is not in any room.
        if (gameState.getRoomId() <= 0) {
            logger.writeLogMessage(
                    "Received active-game recovery payload while not in a room.",
                    LogLevel.ERROR
            );
            return false;
        }

        String[] args = msg.args();
        if (args.length < 2 || args.length > 6) {
            logger.writeLogMessage(
                    "Invalid RECONNECT_OK argument count: " + args.length,
                    LogLevel.ERROR
            );
            return false;
        }

        // --- 1. Validate every field before mutating gameState ---
        Integer scoreLimit = parseStrictInt(msg.arg(0));
        Integer activeId = parseStrictInt(msg.arg(1));
        if (scoreLimit == null || scoreLimit <= 0) {
            logger.writeLogMessage("Invalid score limit in RECONNECT_OK: " + msg.arg(0), LogLevel.ERROR);
            return false;
        }
        if (activeId == null || activeId < -1) {
            logger.writeLogMessage("Invalid active player ID in RECONNECT_OK: " + msg.arg(1), LogLevel.ERROR);
            return false;
        }

        boolean isActiveGame = activeId >= 0;
        if (isActiveGame) {
            // Active game recovery requires all 6 fields to be present and non-blank.
            if (args.length != 6) {
                logger.writeLogMessage(
                        "Incomplete active-game RECONNECT_OK payload: expected 6 fields, got " + args.length,
                        LogLevel.ERROR
                );
                return false;
            }
            for (int i = 2; i <= 5; i++) {
                if (msg.arg(i).isBlank()) {
                    logger.writeLogMessage(
                            "Missing required field at index " + i + " in active-game RECONNECT_OK.",
                            LogLevel.ERROR
                    );
                    return false;
                }
            }
        }

        Set<Integer> playerIds = null;
        if (args.length > 2 && !msg.arg(2).isBlank()) {
            playerIds = validatePlayerScores(msg.arg(2));
            if (playerIds == null) {
                return false;
            }
        }

        if (isActiveGame && (playerIds == null || !playerIds.contains(activeId))) {
            logger.writeLogMessage(
                    "Active player ID " + activeId + " is missing from RECONNECT_OK score list.",
                    LogLevel.ERROR
            );
            return false;
        }

        Integer roundScore = null;
        if (args.length > 3 && !msg.arg(3).isBlank()) {
            roundScore = parseStrictInt(msg.arg(3));
            if (roundScore == null || roundScore < 0) {
                logger.writeLogMessage("Invalid round score in RECONNECT_OK: " + msg.arg(3), LogLevel.ERROR);
                return false;
            }
        }

        int[] diceValues = null;
        if (args.length > 4 && !msg.arg(4).isBlank()) {
            // 0 represents an unrolled die at the start of a turn; valid faces are 1-6.
            diceValues = parseValidatedIntArray(msg.arg(4), DICE_COUNT, 0, 6, "die value");
            if (diceValues == null) {
                return false;
            }
        }

        int[] diceStates = null;
        if (args.length > 5 && !msg.arg(5).isBlank()) {
            diceStates = parseValidatedIntArray(msg.arg(5), DICE_COUNT, 0, MAX_DIE_STATE, "die state");
            if (diceStates == null) {
                return false;
            }
        }

        // An unrolled die (value 0) cannot be locked.
        if (diceValues != null && diceStates != null) {
            for (int i = 0; i < diceValues.length; i++) {
                if (diceValues[i] == 0 && diceStates[i] != 0) {
                    logger.writeLogMessage(
                            "Invalid RECONNECT_OK state: unrolled die at index " + i + " cannot be locked.",
                            LogLevel.ERROR
                    );
                    return false;
                }
            }
        }

        // --- 2. Commit validated state ---
        gameState.setScoreLimit(scoreLimit);
        gameState.resetTurn();
        gameState.setActivePlayerId(activeId);

        // Ensure the local player and username are present in the player map.
        int myId = gameState.getMyPlayerId();
        gameState.getRoomPlayersMap().putIfAbsent(
                myId,
                new PlayerInfo(myId, gameState.getMyUsername(), 0, true)
        );

        if (playerIds != null) {
            parsePlayerScores(msg.arg(2));
        }

        if (roundScore != null) {
            gameState.setCurrentTurnScore(roundScore);
        }

        if (diceValues != null) {
            // Pass validated values directly so unrolled dice (0) do not trigger parseDiceArray's 1-6 check.
            gameState.setDice(diceValues);
        }

        if (diceStates != null) {
            parseDiceStates(msg.arg(5));
        }

        if (activeId < 0) {
            gameState.setState(PlayerState.WAITING_IN_ROOM);
        } else if (activeId == myId) {
            gameState.setState(PlayerState.PLAYING_ACTIVE);
        } else {
            gameState.setState(PlayerState.PLAYING_PASSIVE);
        }

        return true;
    }

    private boolean isOutsideGamePayload(Message msg) {
        // Lobby and waiting-room recovery uses only the round-score field at index 3.
        // It may arrive with trailing arguments omitted or represented by empty fields.
        String[] args = msg.args();
        if (args.length == 0) {
            return true;
        }
        // Accepts empty payloads such as "|||0||" (works whether trailing empty tokens are kept or dropped).
        for (int i = 0; i < args.length; i++) {
            String value = args[i];
            if (i == 3) {
                if (value != null && !value.isBlank() && !value.equals("0")) {
                    return false;
                }
            } else if (value != null && !value.isBlank()) {
                return false;
            }
        }
        return true;
    }

    /**
     * Strictly validates reconnect score entries before any recovery state is committed.
     * Duplicate IDs, malformed pairs, negative scores, and negative player IDs are rejected.
     */
    private Set<Integer> validatePlayerScores(String raw) {
        String[] entries = raw.split(",", -1);
        Set<Integer> seenIds = new HashSet<>();

        for (String entry : entries) {
            String[] parts = entry.split(":", -1);
            if (parts.length != 2) {
                logger.writeLogMessage("Malformed player score entry in RECONNECT_OK: " + entry, LogLevel.ERROR);
                return null;
            }

            Integer playerId = parseStrictInt(parts[0]);
            Integer score = parseStrictInt(parts[1]);
            if (playerId == null || playerId < 0 || score == null || score < 0) {
                logger.writeLogMessage("Invalid player ID or score in RECONNECT_OK: " + entry, LogLevel.ERROR);
                return null;
            }

            // Reject duplicate player IDs.
            if (!seenIds.add(playerId)) {
                logger.writeLogMessage("Duplicate player ID in RECONNECT_OK scores: " + playerId, LogLevel.ERROR);
                return null;
            }
        }

        return seenIds;
    }

    /**
     * Parses an exactly sized numeric array and applies a caller-provided inclusive range.
     * A failed value is logged and reported to the recovery caller as {@code null}.
     */
    private int[] parseValidatedIntArray(String raw, int expectedLength, int min, int max, String label) {
        String[] parts = raw.split(",", -1);
        if (parts.length != expectedLength) {
            logger.writeLogMessage(
                    "Invalid " + label + " array length in RECONNECT_OK: expected " + expectedLength + ", got " + parts.length,
                    LogLevel.ERROR
            );
            return null;
        }

        int[] values = new int[expectedLength];
        for (int i = 0; i < expectedLength; i++) {
            Integer value = parseStrictInt(parts[i]);
            if (value == null || value < min || value > max) {
                logger.writeLogMessage("Invalid " + label + " in RECONNECT_OK: " + parts[i], LogLevel.ERROR);
                return null;
            }
            values[i] = value;
        }

        return values;
    }

    /**
     * Parses decimal integers without accepting signs, blanks, or alternate numeric formats.
     * Returning {@code null} lets callers distinguish an invalid field from an integer zero.
     */
    private Integer parseStrictInt(String raw) {
        if (raw == null || raw.isEmpty() || raw.startsWith("+")) {
            return null;
        }
        try {
            return Integer.parseInt(raw);
        } catch (NumberFormatException e) {
            return null;
        }
    }

    /**
     * Throws for a server message that is impossible in the client's current state.
     * This prevents out-of-state protocol frames from partially changing the UI or game model.
     */
    private void requireServerState(PlayerState... allowedStates) {
        PlayerState current = gameState.getState();
        for (PlayerState allowed : allowedStates) {
            if (current == allowed) {
                return;
            }
        }
        throw new IllegalStateException(
                "expected " + Arrays.toString(allowedStates) + ", current state is " + current
        );
    }

    /**
     * Strictly parses a unique ID-to-username list, as used by START_GAME.
     * Malformed entries, negative IDs, empty names, and duplicate IDs are rejected.
     */
    private Map<Integer, String> parseValidatedPlayerDescriptions(String raw) {
        if (raw == null || raw.isBlank()) {
            return null;
        }
        Map<Integer, String> players = new LinkedHashMap<>();
        for (String entry : raw.split(",", -1)) {
            String[] pair = entry.split(":", -1);
            if (pair.length != 2) {
                return null;
            }
            Integer id = parseStrictInt(pair[0]);
            String name = pair[1].trim();
            if (id == null || id < 0 || name.isEmpty() || players.putIfAbsent(id, name) != null) {
                return null;
            }
        }
        return players;
    }

    /**
     * Counts malformed server messages.
     * After a small retryable threshold, the controller closes the connection instead of
     * allowing repeated invalid frames to corrupt or freeze the current UI state.
     */
    private synchronized void handleProtocolViolation(String reason) {
        invalidMessageCount++;
        logger.writeLogMessage("Invalid server message (" + invalidMessageCount + "/" + MAX_INVALID_MESSAGES + "): " + reason, LogLevel.ERROR);
        if (invalidMessageCount < MAX_INVALID_MESSAGES) {
            uiListener.onServerError(-1, "Invalid message (" + invalidMessageCount + "/" + MAX_INVALID_MESSAGES + "): " + reason);
            return;
        }

        invalidMessageCount = 0;
        closeConnectionWithoutCallback("Invalid data from server: " + reason);
        gameState.resetAll();

        uiListener.onServerError(-1, "Closed connection – " + reason);
        uiListener.onStateUpdated(gameState);
    }

    /**
     * Closes the network socket without allowing the disconnect callback to start reconnection.
     * This is used for protocol violations, server errors, and explicit logout cleanup.
     */
    private void closeConnectionWithoutCallback(String reason) {
        // Suppress the synchronous or racing onDisconnected callback while closing.
        manualDisconnect = true;
        awaitingReconnect = false;
        disconnectHandled = true;
        stopReconnectLoop();
        network.disconnect(reason);
    }
}
