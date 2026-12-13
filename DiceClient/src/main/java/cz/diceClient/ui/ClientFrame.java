package cz.diceClient.ui;

import cz.diceClient.Logger;
import cz.diceClient.controller.GameController;
import cz.diceClient.controller.GameListener;
import cz.diceClient.model.*;

import javax.swing.*;
import javax.swing.border.EmptyBorder;
import javax.swing.table.DefaultTableCellRenderer;
import javax.swing.table.DefaultTableModel;
import java.awt.*;
import java.awt.event.WindowAdapter;
import java.awt.event.WindowEvent;
import java.util.Comparator;
import java.util.List;

/** Main Swing window managing all client screens via CardLayout. */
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
    private final JButton connectButton = new JButton("Connect & Login");

    // Lobby screen components
    private final JPanel roomsListPanel = new JPanel();

    // Waiting screen components
    private final JLabel waitingRoomTitleLabel = new JLabel("Waiting Room");
    private final JLabel waitingPlayersCountLabel = new JLabel("Waiting for more players...");
    private final DefaultListModel<String> waitingPlayersListModel = new DefaultListModel<>();

    // Game screen components
    private final JLabel gameRoomInfoLabel = new JLabel("Room #");
    private final JLabel turnStatusLabel = new JLabel("Turn status");
    private final JLabel turnScoreLabel = new JLabel("Current turn score: 0");
    private final DefaultTableModel scoreboardModel;
    private final DiceButton[] diceButtons = new DiceButton[6];
    private final JButton rollButton = new JButton("Roll Dice");
    private final JButton endTurnButton = new JButton("Bank & End Turn");

    private volatile boolean exitingApplication = false;

    public ClientFrame(Logger logger) {
        super("Dice Client");
        this.logger = logger;
        this.controller = new GameController(this, logger);

        this.scoreboardModel = new DefaultTableModel(
                new String[]{"Player", "Total Score", "Connection Status"}, 0) {
            @Override
            public boolean isCellEditable(int row, int column) {
                return false;
            }
        };

        initializeFrame();
    }

    private void initializeFrame() {
        setDefaultCloseOperation(WindowConstants.DO_NOTHING_ON_CLOSE);
        setSize(860, 620);
        setMinimumSize(new Dimension(760, 540));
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
        connectButton.setFont(new Font("SansSerif", Font.BOLD, 14));
        card.add(connectButton, gbc);

        connectButton.addActionListener(e -> submitLogin());
        usernameField.addActionListener(e -> submitLogin());

        wrapper.add(card);
        return wrapper;
    }

    private void submitLogin() {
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

    private JPanel buildLobbyPanel() {
        JPanel panel = new JPanel(new BorderLayout(12, 12));
        panel.setBorder(new EmptyBorder(16, 20, 16, 20));

        JPanel topControls = new JPanel(new BorderLayout());
        JLabel title = new JLabel("Available Game Rooms");
        title.setFont(new Font("SansSerif", Font.BOLD, 18));

        JPanel buttons = new JPanel(new FlowLayout(FlowLayout.RIGHT, 8, 0));
        JButton refreshBtn = new JButton("Refresh");
        JButton createRoomBtn = new JButton("Create Room");
        createRoomBtn.setFont(new Font("SansSerif", Font.BOLD, 13));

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

                JButton joinBtn = new JButton("Join");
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

        JButton leaveBtn = new JButton("Leave Room");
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

    private JPanel buildGamePanel() {
        JPanel panel = new JPanel(new BorderLayout(14, 14));
        panel.setBorder(new EmptyBorder(16, 20, 16, 20));

        // Top match info bar
        JPanel matchHeader = new JPanel(new BorderLayout());
        gameRoomInfoLabel.setFont(new Font("SansSerif", Font.BOLD, 15));
        turnStatusLabel.setFont(new Font("SansSerif", Font.BOLD, 16));
        matchHeader.add(gameRoomInfoLabel, BorderLayout.WEST);
        matchHeader.add(turnStatusLabel, BorderLayout.EAST);

        // Players scoreboard table
        JTable scoreboardTable = new JTable(scoreboardModel);
        scoreboardTable.setRowHeight(28);
        scoreboardTable.setFont(new Font("SansSerif", Font.PLAIN, 14));
        scoreboardTable.getTableHeader().setFont(new Font("SansSerif", Font.BOLD, 13));
        scoreboardTable.setDefaultRenderer(Object.class, new DefaultTableCellRenderer() {
            @Override
            public Component getTableCellRendererComponent(JTable table, Object value,
                                                           boolean isSelected, boolean hasFocus, int row, int col) {
                Component c = super.getTableCellRendererComponent(table, value, isSelected, hasFocus, row, col);
                String statusText = String.valueOf(table.getValueAt(row, 2));
                if (statusText.contains("Temporarily")) {
                    c.setForeground(new Color(180, 83, 9));
                } else if (statusText.contains("Permanently")) {
                    c.setForeground(new Color(185, 28, 28));
                } else {
                    c.setForeground(new Color(22, 101, 52));
                }
                return c;
            }
        });

        JScrollPane tableScroll = new JScrollPane(scoreboardTable);
        tableScroll.setPreferredSize(new Dimension(0, 165));
        tableScroll.setBorder(BorderFactory.createTitledBorder("Scoreboard & Player Status"));

        // Center dice arena
        JPanel diceSection = new JPanel(new BorderLayout(8, 10));
        diceSection.setBorder(BorderFactory.createTitledBorder("Dice Board"));

        turnScoreLabel.setFont(new Font("SansSerif", Font.BOLD, 16));
        turnScoreLabel.setHorizontalAlignment(SwingConstants.CENTER);
        diceSection.add(turnScoreLabel, BorderLayout.NORTH);

        JPanel diceRow = new JPanel(new FlowLayout(FlowLayout.CENTER, 12, 12));
        for (int i = 0; i < 6; i++) {
            final int dieIndex = i;
            diceButtons[i] = new DiceButton(i);
            diceButtons[i].addActionListener(e -> controller.toggleDieSelection(dieIndex));
            diceRow.add(diceButtons[i]);
        }
        diceSection.add(diceRow, BorderLayout.CENTER);

        // Bottom action buttons
        JPanel actionBar = new JPanel(new FlowLayout(FlowLayout.CENTER, 16, 6));
        rollButton.setFont(new Font("SansSerif", Font.BOLD, 14));
        endTurnButton.setFont(new Font("SansSerif", Font.BOLD, 14));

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

    // =========================================================================
    // GameListener Callbacks (Always dispatched onto the Swing EDT)
    // =========================================================================

    @Override
    public void onStateUpdated(GameState state) {
        SwingUtilities.invokeLater(() -> {
            if (exitingApplication && state.getState() == PlayerState.DISCONNECTED) {
                dispose();
                System.exit(0);
                return;
            }

            if (state.getMyPlayerId() >= 0 && state.getMyUsername() != null) {
                playerHeaderLabel.setText(String.format("Logged in as: %s (ID %d)",
                        state.getMyUsername(), state.getMyPlayerId()));
            } else {
                playerHeaderLabel.setText("Not logged in");
            }

            PlayerState current = state.getState();
            switch (current) {
                case DISCONNECTED, CONNECTED -> {
                    connectButton.setEnabled(true);
                    cardLayout.show(mainCards, CARD_LOGIN);
                }
                case LOBBY -> {
                    refreshRoomsList(state.getAvailableRooms());
                    cardLayout.show(mainCards, CARD_LOBBY);
                }
                case WAITING_IN_ROOM -> {
                    updateWaitingRoomView(state);
                    cardLayout.show(mainCards, CARD_WAITING);
                }
                case PLAYING_ACTIVE, PLAYING_PASSIVE -> {
                    updateGameView(state);
                    cardLayout.show(mainCards, CARD_GAME);
                }
                case RECONNECTING -> {
                    showErrorBanner("Connection lost. Attempting to reconnect to server...");
                    rollButton.setEnabled(false);
                    endTurnButton.setEnabled(false);
                }
            }
        });
    }

    @Override
    public void onServerError(int errorCode, String message) {
        SwingUtilities.invokeLater(() -> {
            connectButton.setEnabled(true);
            String prefix = errorCode >= 0 ? "[Error " + errorCode + "] " : "";
            showErrorBanner(prefix + message);
        });
    }

    @Override
    public void onInfoMessage(String message) {
        SwingUtilities.invokeLater(() -> showInfoBanner(message));
    }

    @Override
    public void onGameOver(int winnerId, List<PlayerInfo> finalStandings) {
        SwingUtilities.invokeLater(() -> showGameOverDialog(winnerId, finalStandings));
    }

    // =========================================================================
    // View Synchronization Helpers
    // =========================================================================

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

    private void updateGameView(GameState state) {
        boolean isMyTurn = state.getState() == PlayerState.PLAYING_ACTIVE;
        gameRoomInfoLabel.setText(String.format("Room #%d  |  Target Score: %d",
                state.getRoomId(), state.getScoreLimit()));

        if (isMyTurn) {
            turnStatusLabel.setText("YOUR TURN");
            turnStatusLabel.setForeground(new Color(22, 101, 52));
        } else {
            PlayerInfo activePlayer = state.getRoomPlayersMap().get(state.getActivePlayerId());
            String activeName = activePlayer != null ? activePlayer.username() : ("Player #" + state.getActivePlayerId());
            turnStatusLabel.setText("Opponent's turn: " + activeName);
            turnStatusLabel.setForeground(new Color(100, 116, 139));
        }

        // Update scoreboard table
        scoreboardModel.setRowCount(0);
        for (PlayerInfo p : state.getRoomPlayers()) {
            String nameLabel = p.username() + (p.id() == state.getMyPlayerId() ? " (You)" : "");
            if (p.id() == state.getActivePlayerId()) {
                nameLabel = "> " + nameLabel;
            }
            scoreboardModel.addRow(new Object[]{
                    nameLabel,
                    p.totalScore(),
                    p.status().getDisplayText()
            });
        }

        // Update dice board
        int[] dice = state.getDice();
        boolean[] locked = state.getLockedDice();
        boolean hasRolledThisTurn = false;
        for (int val : dice) {
            if (val > 0) {
                hasRolledThisTurn = true;
                break;
            }
        }

        for (int i = 0; i < 6; i++) {
            diceButtons[i].updateDie(dice[i], locked[i], isMyTurn && hasRolledThisTurn);
        }

        String bustSuffix = state.isLastRollBusted() ? "  —  BUST!" : "";
        turnScoreLabel.setText("Current turn score: " + state.getCurrentTurnScore() + bustSuffix);

        rollButton.setEnabled(isMyTurn);
        endTurnButton.setEnabled(isMyTurn && hasRolledThisTurn && state.getCurrentTurnScore() > 0);
    }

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
            String name = p.username() + (p.id() == statePlayerIdSafe(p) ? "" : "");
            finalModel.addRow(new Object[]{
                    rank++,
                    name,
                    p.totalScore(),
                    isWinner ? "WINNER" : "-"
            });
        }

        JTable resultsTable = new JTable(finalModel);
        resultsTable.setRowHeight(28);
        resultsTable.setFont(new Font("SansSerif", Font.PLAIN, 14));
        resultsTable.setDefaultRenderer(Object.class, new DefaultTableCellRenderer() {
            @Override
            public Component getTableCellRendererComponent(JTable table, Object value,
                                                           boolean isSelected, boolean hasFocus, int row, int col) {
                Component c = super.getTableCellRendererComponent(table, value, isSelected, hasFocus, row, col);
                boolean isWinnerRow = "WINNER".equals(table.getValueAt(row, 3));
                if (isWinnerRow) {
                    c.setBackground(new Color(220, 252, 231));
                    c.setFont(c.getFont().deriveFont(Font.BOLD));
                } else {
                    c.setBackground(Color.WHITE);
                }
                return c;
            }
        });

        JPanel content = new JPanel(new BorderLayout(10, 12));
        content.setPreferredSize(new Dimension(460, 240));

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

    private int statePlayerIdSafe(PlayerInfo p) {
        return p.id();
    }

    private void handleWindowClose() {
        logger.writeLogMessage("Application window closing; initiating clean disconnect", LogLevel.INFO);
        exitingApplication = true;
        controller.disconnectCleanly();

        // Fallback timer ensuring the JVM exits even if the server does not reply with DISCONNECT_OK
        Timer exitTimer = new Timer(1000, e -> {
            dispose();
            System.exit(0);
        });
        exitTimer.setRepeats(false);
        exitTimer.start();
    }

    private void showInfoBanner(String text) {
        statusBannerLabel.setForeground(new Color(30, 41, 59));
        statusBannerLabel.setText(text);
    }

    private void showErrorBanner(String text) {
        statusBannerLabel.setForeground(new Color(185, 28, 28));
        statusBannerLabel.setText(text);
    }
}
