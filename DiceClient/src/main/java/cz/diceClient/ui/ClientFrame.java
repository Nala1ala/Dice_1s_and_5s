package cz.diceClient.ui;

import cz.diceClient.Logger;
import cz.diceClient.controller.GameController;
import cz.diceClient.controller.GameListener;
import cz.diceClient.model.*;

import javax.swing.*;
import javax.swing.border.EmptyBorder;
import javax.swing.table.DefaultTableCellRenderer;
import javax.swing.table.DefaultTableModel;
import javax.swing.table.JTableHeader;
import java.awt.*;
import java.awt.event.MouseAdapter;
import java.awt.event.MouseEvent;
import java.awt.event.WindowAdapter;
import java.awt.event.WindowEvent;
import java.util.Comparator;
import java.util.List;

/**
 * Main Swing window for the game client.
 * Uses one CardLayout panel for login, lobby, waiting-room, and game screens.
 * Network callbacks arrive from worker threads and are forwarded onto the EDT.
 */
public class ClientFrame extends JFrame implements GameListener {
    private static final String CARD_LOGIN = "LOGIN";
    private static final String CARD_LOBBY = "LOBBY";
    private static final String CARD_WAITING = "WAITING";
    private static final String CARD_GAME = "GAME";

    private final GameController controller;
    private final Logger logger;

    private final CardLayout cardLayout = new CardLayout();
    private final JPanel mainCards = new JPanel(cardLayout);

    // Top status bar
    private final JLabel playerHeaderLabel = new JLabel("Not logged in");
    private final JLabel statusBannerLabel = new JLabel("Enter your nickname to connect.");

    // Login screen components
    private final JTextField hostField = new JTextField("127.0.0.1", 14);
    private final JTextField portField = new JTextField("10000", 6);
    private final JTextField usernameField = new JTextField(16);
    private final ActionButton connectButton = new ActionButton("Connect & Login", ButtonVariant.PRIMARY);

    // Lobby screen components
    private final JPanel roomsListPanel = new JPanel();

    // Waiting screen components
    private final JLabel waitingRoomTitleLabel = new JLabel("Waiting Room");
    private final JLabel waitingPlayersCountLabel = new JLabel("Waiting for more players...");
    private final DefaultListModel<String> waitingPlayersListModel = new DefaultListModel<>();

    // Game screen components
    private final JLabel gameRoomInfoLabel = new JLabel("Room #");
    private final JLabel turnStatusLabel = new JLabel("Turn status");
    private final JLabel bustAlertLabel = new JLabel(" ", SwingConstants.CENTER);
    private final JLabel turnScoreLabel = new JLabel("Current turn score: 0", SwingConstants.CENTER);
    private final DefaultTableModel scoreboardModel;
    private final DiceButton[] diceButtons = new DiceButton[6];
    private final ActionButton rollButton = new ActionButton("Roll Dice", ButtonVariant.PRIMARY);
    private final ActionButton endTurnButton = new ActionButton("Bank & End Turn", ButtonVariant.SUCCESS);

    /*
     * Track the last bust independently of GameState.
     * CHANGE_TURN resets the live dice, but the UI briefly keeps the busted face values visible.
     */
    private String lastBustMessage = null;
    private int[] lastBustedDice = null;
    private int currentActivePlayerId = -1;

    private volatile boolean exitingApplication = false;

    /**
     * Constructs the Swing window and creates the shared controller/listener.
     * UI state is synchronized through {@link GameListener} callbacks on the EDT.
     */
    /**
     * Creates the main frame, initializes the read-only scoreboard model, and builds all screens.
     *
     * @param logger shared file logger used for window and connection events
     */
    public ClientFrame(Logger logger) {
        super("Dice Client");
        this.logger = logger;
        this.controller = new GameController(this, logger);

        this.scoreboardModel = new DefaultTableModel(
                new String[]{"Player", "Total Score", "Turn", "Connection Status"}, 0) {
            @Override
            public boolean isCellEditable(int row, int column) {
                return false;
            }
        };

        initializeFrame();
    }

    /**
     * Installs frame-level behavior and adds each screen to the central CardLayout.
     * DO_NOTHING_ON_CLOSE deliberately routes window closure through handleWindowClose().
     */
    private void initializeFrame() {
        setDefaultCloseOperation(WindowConstants.DO_NOTHING_ON_CLOSE);
        setSize(880, 650);
        setMinimumSize(new Dimension(780, 560));
        setLocationRelativeTo(null);
        setLayout(new BorderLayout());

        addWindowListener(new WindowAdapter() {
            @Override
            public void windowClosing(WindowEvent e) {
                handleWindowClose();
            }
        });

        add(buildHeaderBar(), BorderLayout.NORTH);

        mainCards.add(buildLoginPanel(), CARD_LOGIN);
        mainCards.add(buildLobbyPanel(), CARD_LOBBY);
        mainCards.add(buildWaitingPanel(), CARD_WAITING);
        mainCards.add(buildGamePanel(), CARD_GAME);
        add(mainCards, BorderLayout.CENTER);

        add(buildStatusBar(), BorderLayout.SOUTH);

        cardLayout.show(mainCards, CARD_LOGIN);
    }

    /** Builds the fixed application title and logged-in player header. */
    private JPanel buildHeaderBar() {
        JPanel header = new JPanel(new BorderLayout());
        header.setBackground(new Color(30, 41, 59));
        header.setBorder(new EmptyBorder(10, 16, 10, 16));

        JLabel title = new JLabel("FARKLE ONLINE");
        title.setForeground(Color.WHITE);
        title.setFont(new Font("SansSerif", Font.BOLD, 16));

        playerHeaderLabel.setForeground(new Color(203, 213, 225));
        playerHeaderLabel.setFont(new Font("SansSerif", Font.PLAIN, 13));

        header.add(title, BorderLayout.WEST);
        header.add(playerHeaderLabel, BorderLayout.EAST);
        return header;
    }

    /** Builds the persistent footer where informational and error messages are displayed. */
    private JPanel buildStatusBar() {
        JPanel footer = new JPanel(new BorderLayout());
        footer.setBackground(new Color(241, 245, 249));
        footer.setBorder(BorderFactory.createCompoundBorder(
                BorderFactory.createMatteBorder(1, 0, 0, 0, new Color(203, 213, 225)),
                new EmptyBorder(8, 16, 8, 16)
        ));
        statusBannerLabel.setFont(new Font("SansSerif", Font.PLAIN, 13));
        footer.add(statusBannerLabel, BorderLayout.CENTER);
        return footer;
    }

    // =========================================================================
    // 1. Login Screen
    // =========================================================================

    /** Builds the login fields and submits a connection using both button and Enter-key actions. */
    private JPanel buildLoginPanel() {
        JPanel wrapper = new JPanel(new GridBagLayout());
        JPanel card = new JPanel(new GridBagLayout());
        card.setBorder(BorderFactory.createCompoundBorder(
                BorderFactory.createLineBorder(new Color(203, 213, 225)),
                new EmptyBorder(24, 32, 24, 32)
        ));
        card.setBackground(Color.WHITE);

        GridBagConstraints gbc = new GridBagConstraints();
        gbc.insets = new Insets(6, 6, 6, 6);
        gbc.fill = GridBagConstraints.HORIZONTAL;

        JLabel heading = new JLabel("Connect to Game Server", SwingConstants.CENTER);
        heading.setFont(new Font("SansSerif", Font.BOLD, 18));
        gbc.gridx = 0;
        gbc.gridy = 0;
        gbc.gridwidth = 2;
        card.add(heading, gbc);

        gbc.gridwidth = 1;
        gbc.gridy = 1;
        gbc.gridx = 0;
        card.add(new JLabel("Server Host:"), gbc);
        gbc.gridx = 1;
        card.add(hostField, gbc);

        gbc.gridy = 2;
        gbc.gridx = 0;
        card.add(new JLabel("Port:"), gbc);
        gbc.gridx = 1;
        card.add(portField, gbc);

        gbc.gridy = 3;
        gbc.gridx = 0;
        card.add(new JLabel("Username:"), gbc);
        gbc.gridx = 1;
        card.add(usernameField, gbc);

        gbc.gridy = 4;
        gbc.gridx = 0;
        gbc.gridwidth = 2;
        gbc.insets = new Insets(14, 6, 4, 6);
        card.add(connectButton, gbc);

        connectButton.addActionListener(e -> submitLogin());
        usernameField.addActionListener(e -> submitLogin());

        wrapper.add(card);
        return wrapper;
    }

    /**
     * Validates login fields and starts the network login action.
     * The protocol cannot accept separator characters in usernames, so they are rejected here first.
     */
    private void submitLogin() {
        // Validate UI-only fields before the controller opens a socket or sends CONNECT_REQ.
        String host = hostField.getText().trim();
        String portStr = portField.getText().trim();
        String username = usernameField.getText().trim();

        if (host.isEmpty() || username.isEmpty()) {
            showErrorBanner("Server host and username must not be empty.");
            return;
        }
        if (username.contains("|") || username.contains(",") || username.contains(":")) {
            showErrorBanner("Username cannot contain '|', ',', or ':' characters.");
            return;
        }

        int port;
        try {
            port = Integer.parseInt(portStr);
            if (port < 1 || port > 65535) {
                throw new NumberFormatException();
            }
        } catch (NumberFormatException ex) {
            showErrorBanner("Port must be a valid number between 1 and 65535.");
            return;
        }

        connectButton.setEnabled(false);
        showInfoBanner("Connecting to " + host + ":" + port + "...");
        controller.connectAndLogin(host, port, username);
    }

    // =========================================================================
    // 2. Lobby Screen & Create Room Form
    // =========================================================================

    /** Builds lobby controls and the scrollable room-list container. */
    private JPanel buildLobbyPanel() {
        JPanel panel = new JPanel(new BorderLayout(12, 12));
        panel.setBorder(new EmptyBorder(16, 20, 16, 20));

        JPanel topControls = new JPanel(new BorderLayout());
        JLabel title = new JLabel("Available Game Rooms");
        title.setFont(new Font("SansSerif", Font.BOLD, 18));

        JPanel buttons = new JPanel(new FlowLayout(FlowLayout.RIGHT, 8, 0));
        ActionButton refreshBtn = new ActionButton("Refresh", ButtonVariant.SECONDARY);
        ActionButton createRoomBtn = new ActionButton("Create Room", ButtonVariant.PRIMARY);

        refreshBtn.addActionListener(e -> controller.requestRoomList());
        createRoomBtn.addActionListener(e -> openCreateRoomDialog());

        buttons.add(refreshBtn);
        buttons.add(createRoomBtn);

        topControls.add(title, BorderLayout.WEST);
        topControls.add(buttons, BorderLayout.EAST);

        roomsListPanel.setLayout(new BoxLayout(roomsListPanel, BoxLayout.Y_AXIS));
        JScrollPane scrollPane = new JScrollPane(roomsListPanel);
        scrollPane.getVerticalScrollBar().setUnitIncrement(16);

        panel.add(topControls, BorderLayout.NORTH);
        panel.add(scrollPane, BorderLayout.CENTER);
        return panel;
    }

    /**
     * Opens a bounded room creation dialog.
     * Spinner limits keep generated protocol values within the server's supported ranges.
     */
    private void openCreateRoomDialog() {
        JSpinner capacitySpinner = new JSpinner(new SpinnerNumberModel(2, 2, 6, 1));
        JSpinner scoreLimitSpinner = new JSpinner(new SpinnerNumberModel(2000, 500, 20000, 500));

        JPanel form = new JPanel(new GridLayout(2, 2, 10, 10));
        form.add(new JLabel("Player Capacity (2 - 6):"));
        form.add(capacitySpinner);
        form.add(new JLabel("Target Score Limit:"));
        form.add(scoreLimitSpinner);

        int result = JOptionPane.showConfirmDialog(
                this,
                form,
                "Create New Room",
                JOptionPane.OK_CANCEL_OPTION,
                JOptionPane.PLAIN_MESSAGE
        );

        if (result == JOptionPane.OK_OPTION) {
            int capacity = (Integer) capacitySpinner.getValue();
            int scoreLimit = (Integer) scoreLimitSpinner.getValue();
            controller.createRoom(capacity, scoreLimit);
        }
    }

    /**
     * Rebuilds the lobby room rows from the latest server snapshot.
     * Rooms already playing or with no free seat are shown but their Join buttons are disabled.
     */
    private void refreshRoomsList(List<RoomInfo> rooms) {
        roomsListPanel.removeAll();

        if (rooms.isEmpty()) {
            JLabel emptyLabel = new JLabel("No rooms currently available. Create a new room to start playing!");
            emptyLabel.setBorder(new EmptyBorder(20, 12, 20, 12));
            emptyLabel.setFont(new Font("SansSerif", Font.ITALIC, 14));
            roomsListPanel.add(emptyLabel);
        } else {
            for (RoomInfo room : rooms) {
                JPanel row = new JPanel(new BorderLayout(12, 0));
                row.setMaximumSize(new Dimension(Integer.MAX_VALUE, 58));
                row.setBackground(Color.WHITE);
                row.setBorder(BorderFactory.createCompoundBorder(
                        BorderFactory.createMatteBorder(0, 0, 1, 0, new Color(226, 232, 240)),
                        new EmptyBorder(10, 14, 10, 14)
                ));

                String details = String.format(
                        "Room #%d   |   Players: %d / %d   |   Score Limit: %d   |   Status: %s",
                        room.roomId(),
                        room.playerCount(),
                        room.capacity(),
                        room.scoreLimit(),
                        room.playing() ? "In Progress" : "Waiting"
                );
                JLabel infoLabel = new JLabel(details);
                infoLabel.setFont(new Font("SansSerif", Font.PLAIN, 14));

                ActionButton joinBtn = new ActionButton("Join Room", ButtonVariant.SUCCESS);
                boolean joinable = !room.playing() && room.playerCount() < room.capacity();
                joinBtn.setEnabled(joinable);
                joinBtn.addActionListener(e -> controller.joinRoom(room.roomId()));

                row.add(infoLabel, BorderLayout.CENTER);
                row.add(joinBtn, BorderLayout.EAST);
                roomsListPanel.add(row);
            }
        }

        roomsListPanel.revalidate();
        roomsListPanel.repaint();
    }

    // =========================================================================
    // 3. Waiting Room Screen
    // =========================================================================

    /** Builds the waiting-room summary and player list, plus the Leave Room action. */
    private JPanel buildWaitingPanel() {
        JPanel panel = new JPanel(new BorderLayout(12, 12));
        panel.setBorder(new EmptyBorder(24, 32, 24, 32));

        JPanel infoBox = new JPanel();
        infoBox.setLayout(new BoxLayout(infoBox, BoxLayout.Y_AXIS));
        waitingRoomTitleLabel.setFont(new Font("SansSerif", Font.BOLD, 20));
        waitingPlayersCountLabel.setFont(new Font("SansSerif", Font.PLAIN, 14));
        waitingPlayersCountLabel.setForeground(new Color(71, 85, 105));

        infoBox.add(waitingRoomTitleLabel);
        infoBox.add(Box.createVerticalStrut(6));
        infoBox.add(waitingPlayersCountLabel);

        JList<String> playersList = new JList<>(waitingPlayersListModel);
        playersList.setFont(new Font("SansSerif", Font.PLAIN, 14));
        JScrollPane scrollPane = new JScrollPane(playersList);
        scrollPane.setBorder(BorderFactory.createTitledBorder("Players currently in room"));

        ActionButton leaveBtn = new ActionButton("Leave Room", ButtonVariant.DANGER);
        leaveBtn.addActionListener(e -> controller.leaveRoom());
        JPanel bottom = new JPanel(new FlowLayout(FlowLayout.RIGHT));
        bottom.add(leaveBtn);

        panel.add(infoBox, BorderLayout.NORTH);
        panel.add(scrollPane, BorderLayout.CENTER);
        panel.add(bottom, BorderLayout.SOUTH);
        return panel;
    }

    // =========================================================================
    // 4-7. Active & Passive Game Board Screen
    // =========================================================================

    /**
     * Builds the shared active/passive game view.
     * Cell renderers derive turn and disconnect colors from rendered table values.
     */
    private JPanel buildGamePanel() {
        JPanel panel = new JPanel(new BorderLayout(14, 14));
        panel.setBorder(new EmptyBorder(16, 20, 16, 20));

        // Top match info bar
        JPanel matchHeader = new JPanel(new BorderLayout());
        gameRoomInfoLabel.setFont(new Font("SansSerif", Font.BOLD, 15));
        turnStatusLabel.setFont(new Font("SansSerif", Font.BOLD, 16));
        matchHeader.add(gameRoomInfoLabel, BorderLayout.WEST);
        matchHeader.add(turnStatusLabel, BorderLayout.EAST);

        // Players scoreboard table (centered alignment + active player row highlight)
        JTable scoreboardTable = new JTable(scoreboardModel);
        styleTable(scoreboardTable);
        scoreboardTable.setDefaultRenderer(Object.class, new DefaultTableCellRenderer() {
            @Override
            public Component getTableCellRendererComponent(JTable table, Object value,
                                                           boolean isSelected, boolean hasFocus, int row, int col) {
                JLabel cell = (JLabel) super.getTableCellRendererComponent(
                        table, value, isSelected, hasFocus, row, col);
                cell.setHorizontalAlignment(SwingConstants.CENTER);

                String turnText = String.valueOf(table.getValueAt(row, 2));
                boolean isActiveRow = "ACTIVE TURN".equals(turnText);

                if (isActiveRow) {
                    cell.setBackground(new Color(254, 243, 199)); // Warm amber highlight for active player
                    cell.setFont(cell.getFont().deriveFont(Font.BOLD));
                } else {
                    cell.setBackground(row % 2 == 0 ? Color.WHITE : new Color(248, 250, 252));
                    cell.setFont(cell.getFont().deriveFont(Font.PLAIN));
                }

                if (col == 3) {
                    String statusText = String.valueOf(value);
                    if (statusText.contains("Temporarily")) {
                        cell.setForeground(new Color(180, 83, 9));
                    } else if (statusText.contains("Permanently")) {
                        cell.setForeground(new Color(185, 28, 28));
                    } else {
                        cell.setForeground(new Color(22, 101, 52));
                    }
                } else if (isActiveRow) {
                    cell.setForeground(new Color(120, 53, 15));
                } else {
                    cell.setForeground(new Color(30, 41, 59));
                }
                return cell;
            }
        });

        JScrollPane tableScroll = new JScrollPane(scoreboardTable);
        tableScroll.setPreferredSize(new Dimension(0, 175));
        tableScroll.setBorder(BorderFactory.createTitledBorder("Scoreboard & Player Status"));

        // Center dice arena
        JPanel diceSection = new JPanel(new BorderLayout(8, 8));
        diceSection.setBorder(BorderFactory.createTitledBorder("Dice Board"));

        JPanel diceHeaderPanel = new JPanel();
        diceHeaderPanel.setLayout(new BoxLayout(diceHeaderPanel, BoxLayout.Y_AXIS));

        bustAlertLabel.setAlignmentX(Component.CENTER_ALIGNMENT);
        bustAlertLabel.setFont(new Font("SansSerif", Font.BOLD, 14));
        bustAlertLabel.setOpaque(true);
        bustAlertLabel.setBorder(new EmptyBorder(6, 14, 6, 14));
        bustAlertLabel.setVisible(false);

        turnScoreLabel.setAlignmentX(Component.CENTER_ALIGNMENT);
        turnScoreLabel.setFont(new Font("SansSerif", Font.BOLD, 16));

        diceHeaderPanel.add(bustAlertLabel);
        diceHeaderPanel.add(Box.createVerticalStrut(4));
        diceHeaderPanel.add(turnScoreLabel);
        diceSection.add(diceHeaderPanel, BorderLayout.NORTH);

        // The fixed six-die row is wired once; later rolls only update each button's rendered state.
        JPanel diceRow = new JPanel(new FlowLayout(FlowLayout.CENTER, 12, 10));
        for (int i = 0; i < 6; i++) {
            final int dieIndex = i;
            diceButtons[i] = new DiceButton(i);
            diceButtons[i].addActionListener(e -> controller.toggleDieSelection(dieIndex));
            diceRow.add(diceButtons[i]);
        }
        diceSection.add(diceRow, BorderLayout.CENTER);

        // Bottom action buttons
        JPanel actionBar = new JPanel(new FlowLayout(FlowLayout.CENTER, 16, 6));
        rollButton.addActionListener(e -> controller.rollDice());
        endTurnButton.addActionListener(e -> controller.bankAndEndTurn());

        actionBar.add(rollButton);
        actionBar.add(endTurnButton);
        diceSection.add(actionBar, BorderLayout.SOUTH);

        panel.add(matchHeader, BorderLayout.NORTH);
        panel.add(tableScroll, BorderLayout.CENTER);
        panel.add(diceSection, BorderLayout.SOUTH);
        return panel;
    }

    /**
     * Applies consistent table typography and disables row selection and column reordering.
     * It is shared by the live scoreboard and final standings table.
     */
    private void styleTable(JTable table) {
        table.setRowHeight(34);
        table.setFont(new Font("SansSerif", Font.PLAIN, 14));
        table.setShowVerticalLines(false);
        table.setGridColor(new Color(226, 232, 240));
        table.setRowSelectionAllowed(false);
        table.setFocusable(false);

        JTableHeader header = table.getTableHeader();
        header.setReorderingAllowed(false);
        header.setPreferredSize(new Dimension(0, 34));
        header.setDefaultRenderer(new DefaultTableCellRenderer() {
            @Override
            public Component getTableCellRendererComponent(JTable t, Object value,
                                                           boolean isSelected, boolean hasFocus, int row, int col) {
                JLabel lbl = (JLabel) super.getTableCellRendererComponent(t, value, isSelected, hasFocus, row, col);
                lbl.setHorizontalAlignment(SwingConstants.CENTER);
                lbl.setBackground(new Color(51, 65, 85));
                lbl.setForeground(Color.WHITE);
                lbl.setFont(new Font("SansSerif", Font.BOLD, 13));
                lbl.setBorder(BorderFactory.createMatteBorder(0, 0, 1, 1, new Color(71, 85, 105)));
                return lbl;
            }
        });
    }

    // =========================================================================
    // GameListener Callbacks (Always dispatched onto the Swing EDT)
    // =========================================================================

    /**
     * Posts state-driven card and component updates onto the Swing Event Dispatch Thread.
     * All Swing mutations are kept inside invokeLater even if a network thread calls this method.
     */
    @Override
    public void onStateUpdated(GameState state) {
        SwingUtilities.invokeLater(() -> {
            // A completed clean disconnect is allowed to finish frame disposal once the state reaches DISCONNECTED.
            if (exitingApplication && state.getState() == PlayerState.DISCONNECTED) {
                dispose();
                System.exit(0);
                return;
            }

            // The header is derived from session identity rather than from the current room state.
            if (state.getMyPlayerId() >= 0 && state.getMyUsername() != null) {
                playerHeaderLabel.setText(String.format("Logged in as: %s (ID %d)",
                        state.getMyUsername(), state.getMyPlayerId()));
            } else {
                playerHeaderLabel.setText("Not logged in");
            }

            PlayerState current = state.getState();
            switch (current) {
                case DISCONNECTED, CONNECTED -> {
                    clearBustState();
                    connectButton.setEnabled(true);
                    cardLayout.show(mainCards, CARD_LOGIN);
                }
                case LOBBY -> {
                    clearBustState();
                    refreshRoomsList(state.getAvailableRooms());
                    cardLayout.show(mainCards, CARD_LOBBY);
                }
                case WAITING_IN_ROOM -> {
                    clearBustState();
                    updateWaitingRoomView(state);
                    cardLayout.show(mainCards, CARD_WAITING);
                }
                case PLAYING_ACTIVE, PLAYING_PASSIVE -> {
                    updateGameView(state);
                    cardLayout.show(mainCards, CARD_GAME);
                }
                case RECONNECTING -> {
                    // Preserve the current window while disabling turn actions during session recovery.
                    showErrorBanner("Connection lost. Attempting to reconnect to server...");
                    rollButton.setEnabled(false);
                    endTurnButton.setEnabled(false);
                }
            }
        });
    }

    /** Posts a server error banner onto the Swing Event Dispatch Thread. */
    @Override
    public void onServerError(int errorCode, String message) {
        SwingUtilities.invokeLater(() -> {
            connectButton.setEnabled(true);
            String prefix = errorCode >= 0 ? "[Error " + errorCode + "] " : "";
            showErrorBanner(prefix + message);
        });
    }

    /** Posts an informational status banner onto the Swing Event Dispatch Thread. */
    @Override
    public void onInfoMessage(String message) {
        SwingUtilities.invokeLater(() -> showInfoBanner(message));
    }

    /**
     * Stores bust feedback until the next board update paints the dice and alert.
     * The original rolled values are retained because CHANGE_TURN may already contain zeros.
     */
    @Override
    public void onRollBusted(int playerId, String playerName, int[] dice) {
        SwingUtilities.invokeLater(() -> {
            this.lastBustedDice = dice;
            this.lastBustMessage = "BUST! " + playerName + " rolled no scoring dice (0 pts).";
        });
    }

    /** Clears transient bust feedback and shows final standings as a modal dialog. */
    @Override
    public void onGameOver(int winnerId, List<PlayerInfo> finalStandings) {
        SwingUtilities.invokeLater(() -> {
            clearBustState();
            showGameOverDialog(winnerId, finalStandings);
        });
    }

    // =========================================================================
    // View Synchronization Helpers
    // =========================================================================

    /**
     * Clears transient bust display state without changing live dice or turn data.
     * This is used for room changes and normal state transitions.
     */
    private void clearBustState() {
        lastBustMessage = null;
        lastBustedDice = null;
        bustAlertLabel.setVisible(false);
    }

    /** Synchronizes labels and player entries for the pre-game waiting room. */
    private void updateWaitingRoomView(GameState state) {
        waitingRoomTitleLabel.setText(String.format("Waiting Room #%d (Target Score: %d)",
                state.getRoomId(), state.getScoreLimit()));

        int present = state.getRoomPlayers().size();
        int capacity = state.getCapacity();
        int needed = Math.max(0, capacity - present);

        waitingPlayersCountLabel.setText(needed > 0
                ? String.format("Waiting for %d more player(s) to join (%d / %d)...", needed, present, capacity)
                : "Room is full. Starting game...");

        waitingPlayersListModel.clear();
        for (PlayerInfo p : state.getRoomPlayers()) {
            String suffix = (p.id() == state.getMyPlayerId()) ? " (You)" : "";
            waitingPlayersListModel.addElement(p.username() + " [ID " + p.id() + "]" + suffix);
        }
    }

    /**
     * Synchronizes the complete active/passive game view from one immutable snapshot.
     * It also derives roll completion and button availability, which are UI concerns.
     */
    private void updateGameView(GameState state) {
        boolean isMyTurn = state.getState() == PlayerState.PLAYING_ACTIVE;
        this.currentActivePlayerId = state.getActivePlayerId();

        gameRoomInfoLabel.setText(String.format("Room #%d  |  Target Score: %d",
                state.getRoomId(), state.getScoreLimit()));

        if (isMyTurn) {
            turnStatusLabel.setText("YOUR TURN");
            turnStatusLabel.setForeground(new Color(22, 101, 52));
        } else {
            PlayerInfo activePlayer = state.getRoomPlayersMap().get(currentActivePlayerId);
            String activeName = activePlayer != null ? activePlayer.username() : ("Player #" + currentActivePlayerId);
            turnStatusLabel.setText("Opponent's turn: " + activeName);
            turnStatusLabel.setForeground(new Color(100, 116, 139));
        }

        // Update scoreboard table
        scoreboardModel.setRowCount(0);
        for (PlayerInfo p : state.getRoomPlayers()) {
            boolean isActive = (p.id() == currentActivePlayerId);
            String nameLabel = (isActive ? "▶ " : "") + p.username()
                    + (p.id() == state.getMyPlayerId() ? " (You)" : "");
            scoreboardModel.addRow(new Object[]{
                    nameLabel,
                    p.totalScore(),
                    isActive ? "ACTIVE TURN" : "Waiting",
                    p.status().getDisplayText()
            });
        }

        // Check whether the current active player has already rolled in this turn
        // Detect whether the current turn has rolled at least once from the die values.
        // A value of zero represents an unrolled die.
        int[] dice = state.getDice();
        boolean[] locked = state.getLockedDice();
        boolean hasRolledThisTurn = false;
        for (int val : dice) {
            if (val > 0) {
                hasRolledThisTurn = true;
                break;
            }
        }

        // Clear previous bust notice once the next player makes a new roll
        if (hasRolledThisTurn && !state.isLastRollBusted()) {
            clearBustState();
        }

        // A previous bust remains visible only until a subsequent valid roll has occurred.
        boolean showingPreviousBust = !hasRolledThisTurn && lastBustedDice != null;
        int[] displayedDice = showingPreviousBust ? lastBustedDice : dice;
        boolean showBustedStyle = state.isLastRollBusted() || showingPreviousBust;

        if (lastBustMessage != null && showBustedStyle) {
            bustAlertLabel.setText(lastBustMessage);
            bustAlertLabel.setBackground(new Color(254, 226, 226));
            bustAlertLabel.setForeground(new Color(185, 28, 28));
            bustAlertLabel.setVisible(true);
        } else {
            bustAlertLabel.setVisible(false);
        }

        for (int i = 0; i < 6; i++) {
            diceButtons[i].updateDie(
                    displayedDice[i],
                    !showingPreviousBust && locked[i],
                    isMyTurn && hasRolledThisTurn && !showBustedStyle,
                    showBustedStyle
            );
        }

        // Button availability is intentionally more restrictive than active-player state:
        // Roll is possible after a roll, while End requires a positive turn score.
        turnScoreLabel.setText("Current turn score: " + state.getCurrentTurnScore());

        rollButton.setEnabled(isMyTurn);
        endTurnButton.setEnabled(isMyTurn && hasRolledThisTurn && state.getCurrentTurnScore() > 0);
    }

    /**
     * Builds and shows a ranked final standings table.
     * The supplied standings list is sorted in place so the winner is not duplicated as separate state.
     */
    private void showGameOverDialog(int winnerId, List<PlayerInfo> finalStandings) {
        finalStandings.sort(Comparator.comparingInt(PlayerInfo::totalScore).reversed());

        DefaultTableModel finalModel = new DefaultTableModel(
                new String[]{"Rank", "Player", "Final Score", "Result"}, 0) {
            @Override
            public boolean isCellEditable(int row, int column) {
                return false;
            }
        };

        String winnerName = "Player #" + winnerId;
        int rank = 1;
        for (PlayerInfo p : finalStandings) {
            boolean isWinner = (p.id() == winnerId);
            if (isWinner) {
                winnerName = p.username();
            }
            finalModel.addRow(new Object[]{
                    rank++,
                    p.username(),
                    p.totalScore(),
                    isWinner ? "WINNER" : "-"
            });
        }

        JTable resultsTable = new JTable(finalModel);
        styleTable(resultsTable);
        resultsTable.setDefaultRenderer(Object.class, new DefaultTableCellRenderer() {
            @Override
            public Component getTableCellRendererComponent(JTable table, Object value,
                                                           boolean isSelected, boolean hasFocus, int row, int col) {
                JLabel cell = (JLabel) super.getTableCellRendererComponent(
                        table, value, isSelected, hasFocus, row, col);
                cell.setHorizontalAlignment(SwingConstants.CENTER);

                boolean isWinnerRow = "WINNER".equals(table.getValueAt(row, 3));
                if (isWinnerRow) {
                    cell.setBackground(new Color(220, 252, 231));
                    cell.setForeground(new Color(22, 101, 52));
                    cell.setFont(cell.getFont().deriveFont(Font.BOLD));
                } else {
                    cell.setBackground(Color.WHITE);
                    cell.setForeground(new Color(30, 41, 59));
                }
                return cell;
            }
        });

        JPanel content = new JPanel(new BorderLayout(10, 12));
        content.setPreferredSize(new Dimension(480, 250));

        JLabel banner = new JLabel("Game Over! Winner: " + winnerName, SwingConstants.CENTER);
        banner.setFont(new Font("SansSerif", Font.BOLD, 17));
        banner.setForeground(new Color(22, 101, 52));

        content.add(banner, BorderLayout.NORTH);
        content.add(new JScrollPane(resultsTable), BorderLayout.CENTER);

        JOptionPane.showOptionDialog(
                this,
                content,
                "Match Results",
                JOptionPane.DEFAULT_OPTION,
                JOptionPane.PLAIN_MESSAGE,
                null,
                new Object[]{"Back to Lobby"},
                "Back to Lobby"
        );
    }

    /**
     * Starts a clean disconnect and allows a short grace period for the server confirmation.
     * The timer remains a process-level fallback even if the socket callback never arrives.
     */
    private void handleWindowClose() {
        logger.writeLogMessage("Application window closing; initiating clean disconnect", LogLevel.INFO);
        exitingApplication = true;
        controller.disconnectCleanly();

        Timer exitTimer = new Timer(1000, e -> {
            dispose();
            System.exit(0);
        });
        exitTimer.setRepeats(false);
        exitTimer.start();
    }

    /** Updates the footer for an informational status without changing it to an error color. */
    private void showInfoBanner(String text) {
        statusBannerLabel.setForeground(new Color(30, 41, 59));
        statusBannerLabel.setText(text);
    }

    /** Updates the footer as an error and emphasizes the message in red. */
    private void showErrorBanner(String text) {
        statusBannerLabel.setForeground(new Color(185, 28, 28));
        statusBannerLabel.setText(text);
    }

    // =========================================================================
    // Semantic Colored Button Component
    // =========================================================================

    /**
     * Semantic color variants for custom action buttons.
     * Each variant supplies separate normal and hover background colors.
     */
    private enum ButtonVariant {
        PRIMARY(new Color(37, 99, 235), new Color(29, 78, 216)),    // Blue: Connect, Create, Roll
        SUCCESS(new Color(22, 163, 74), new Color(21, 128, 61)),    // Green: Join, Bank & End Turn
        SECONDARY(new Color(71, 85, 105), new Color(51, 65, 85)),   // Slate: Refresh
        DANGER(new Color(220, 38, 38), new Color(185, 28, 28));     // Red: Leave Room

        final Color normalBg;
        final Color hoverBg;

        ButtonVariant(Color normalBg, Color hoverBg) {
            this.normalBg = normalBg;
            this.hoverBg = hoverBg;
        }
    }

    /**
     * A custom-painted Swing button with semantic colors and explicit enabled/disabled styling.
     * paintComponent draws the background before the base JButton paints its text.
     */
    private static class ActionButton extends JButton {
        private final ButtonVariant variant;
        private boolean hovered = false;

        ActionButton(String text, ButtonVariant variant) {
            super(text);
            this.variant = variant;
            setFont(new Font("SansSerif", Font.BOLD, 13));
            setForeground(Color.WHITE);
            setFocusPainted(false);
            setContentAreaFilled(false);
            setBorderPainted(false);
            setOpaque(false);
            setBorder(new EmptyBorder(9, 18, 9, 18));
            setCursor(Cursor.getPredefinedCursor(Cursor.HAND_CURSOR));

            addMouseListener(new MouseAdapter() {
                @Override
                public void mouseEntered(MouseEvent e) {
                    hovered = true;
                    repaint();
                }

                @Override
                public void mouseExited(MouseEvent e) {
                    hovered = false;
                    repaint();
                }
            });
        }

        @Override
        public void setEnabled(boolean enabled) {
            super.setEnabled(enabled);
            setCursor(enabled
                    ? Cursor.getPredefinedCursor(Cursor.HAND_CURSOR)
                    : Cursor.getDefaultCursor());
            repaint();
        }

        @Override
        protected void paintComponent(Graphics g) {
            Graphics2D g2 = (Graphics2D) g.create();
            g2.setRenderingHint(RenderingHints.KEY_ANTIALIASING, RenderingHints.VALUE_ANTIALIAS_ON);

            if (!isEnabled()) {
                g2.setColor(new Color(226, 232, 240));
                g2.fillRoundRect(0, 0, getWidth(), getHeight(), 10, 10);
                g2.setColor(new Color(203, 213, 225));
                g2.drawRoundRect(0, 0, getWidth() - 1, getHeight() - 1, 10, 10);
                setForeground(new Color(148, 163, 184));
            } else {
                g2.setColor(hovered ? variant.hoverBg : variant.normalBg);
                g2.fillRoundRect(0, 0, getWidth(), getHeight(), 10, 10);
                setForeground(Color.WHITE);
            }

            g2.dispose();
            super.paintComponent(g);
        }
    }
}