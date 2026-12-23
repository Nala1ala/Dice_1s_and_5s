package cz.diceClient;

import cz.diceClient.controller.GameController;
import cz.diceClient.controller.GameListener;
import cz.diceClient.model.GameState;
import cz.diceClient.model.PlayerInfo;
import cz.diceClient.model.PlayerState;
import cz.diceClient.model.RoomInfo;

import java.util.Arrays;
import java.util.List;
import java.util.Scanner;

/**
 * Command-line entry point and text renderer for the dice game client.
 * The controller owns protocol and state behavior; this class only translates commands
 * and displays {@link GameState} snapshots.
 */
public class DiceClient implements GameListener {
    private final GameController controller;
    private Logger logger;

    /** Creates a fresh CLI controller and associates it with a new log file. */
    public DiceClient() {
        this.logger = new Logger();
        this.controller = new GameController(this, logger);
    }

    /**
     * Starts the interactive command loop.
     *
     * @param args command-line arguments (currently unused)
     */
    public static void main(String[] args) {
        new DiceClient().runCli();
    }

    /** Reads commands until input ends or the user requests a clean exit. */
    private void runCli() {
        printHelp();
        try (Scanner scanner = new Scanner(System.in)) {
            while (true) {
                System.out.print("> ");
                if (!scanner.hasNextLine()) break;

                String line = scanner.nextLine().trim();
                if (line.isEmpty()) continue;

                String[] parts = line.split("\\s+");
                String cmd = parts[0].toLowerCase();

                try {
                    switch (cmd) {
                        case "help" -> printHelp();
                        case "connect" -> {
                            // Use the local server defaults when only a username is supplied.
                            if (parts.length == 2) {
                                controller.connectAndLogin("127.0.0.1", 10000, parts[1]);
                            } else if (parts.length >= 4) {
                                controller.connectAndLogin(parts[1], Integer.parseInt(parts[2]), parts[3]);
                            } else {
                                System.out.println("Usage: connect <host> <port> <username> or connect <username>");
                            }
                        }
                        case "rooms" -> controller.requestRoomList();
                        case "create" -> {
                            int cap = parts.length > 1 ? Integer.parseInt(parts[1]) : 2;
                            int limit = parts.length > 2 ? Integer.parseInt(parts[2]) : 2000;
                            controller.createRoom(cap, limit);
                        }
                        case "join" -> {
                            if (parts.length < 2) {
                                System.out.println("Usage: join <roomId>");
                            } else {
                                controller.joinRoom(Integer.parseInt(parts[1]));
                            }
                        }
                        case "leave" -> controller.leaveRoom();
                        case "toggle" -> {
                            if (parts.length < 2) {
                                System.out.println("Usage: toggle <index_0_to_5>");
                            } else {
                                controller.toggleDieSelection(Integer.parseInt(parts[1]));
                            }
                        }
                        case "roll" -> controller.rollDice();
                        case "end" -> controller.bankAndEndTurn();
                        case "quit", "exit" -> {
                            controller.disconnectCleanly();
                            return;
                        }
                        default -> System.out.println("Unknown command. Enter 'help'.");
                    }
                } catch (NumberFormatException e) {
                    System.out.println("Incorrect number format within parameter.");
                }
            }
        }
    }

    /** Prints the supported command syntax and corresponding actions. */
    private void printHelp() {
        System.out.println("""
                Available commands:
                  connect <host> <port> <name>   - connect and log in (or connect <name> for 127.0.0.1:10000)
                  rooms                          - list rooms (LIST_ROOMS_REQ)
                  create <capacity> <limit>      - room creation (CREATE_ROOM_REQ)
                  join <roomId>                  - enter room (JOIN_ROOM_REQ)
                  leave                          - exit room (LEAVE_ROOM_REQ)
                  toggle <0-5>                   - toggle one die selection
                  roll                           - roll dice using the current selection (ROLL_DICE_REQ)
                  end                            - end your turn and bank points (END_TURN_REQ)
                  quit                           - log out and exit (DISCONNECT_REQ)
                """);
    }

    /** Renders the subset of state relevant to the current CLI screen. */
    @Override
    public synchronized void onStateUpdated(GameState state) {
        System.out.println("\n=== STATE: " + state.getState() + " ===");

        if (state.getState() == PlayerState.LOBBY) {
            System.out.println("  Logged in as: " + state.getMyUsername() + " (ID " + state.getMyPlayerId() + ")");
            if (state.getAvailableRooms().isEmpty()) {
                System.out.println("  Rooms: (none available; enter 'rooms' to refresh)");
            } else {
                for (RoomInfo r : state.getAvailableRooms()) {
                    System.out.printf("  Play room #%d | players: %d/%d | limit: %d | playing: %s%n",
                            r.roomId(), r.playerCount(), r.capacity(), r.scoreLimit(), r.playing());
                }
            }
        } else if (state.getState().isInRoom()) {
            System.out.printf("  Room #%d (limit %d) | Players:%n", state.getRoomId(), state.getScoreLimit());
            for (PlayerInfo p : state.getRoomPlayers()) {
                String meTag = (p.id() == state.getMyPlayerId()) ? " [ME]" : "";
                String activeTag = (p.id() == state.getActivePlayerId()) ? " <-- ACTIVE" : "";
                String onlineTag = p.connected() ? "" : " (OFFLINE)";
                System.out.printf("    ID %d: %-12s | score: %d%s%s%s%n",
                        p.id(), p.username(), p.totalScore(), meTag, activeTag, onlineTag);
            }

            if (state.getState() == PlayerState.PLAYING_ACTIVE || state.getState() == PlayerState.PLAYING_PASSIVE) {
                System.out.println("  Dice:       " + Arrays.toString(state.getDice()));
                System.out.println("  Dice mask: " + state.buildDiceMask());
                System.out.printf("  Turn score: %d | Busted: %s", state.getCurrentTurnScore(), state.isLastRollBusted());
            }
        }
        System.out.print("> ");
    }

    @Override
    public synchronized void onInfoMessage(String message) {
        System.out.println("\n[INFO] " + message);
        System.out.print("> ");
    }

    @Override
    public synchronized void onServerError(int code, String message) {
        System.out.println("\n[SERVER ERROR " + code + "] " + message);
        System.out.print("> ");
    }

    /** CLI game-over display is intentionally handled only by the Swing interface. */
    @Override
    public void onGameOver(int winnerId, List<PlayerInfo> finalStandings) {

    }

    /** CLI bust details are printed through the next state snapshot. */
    @Override
    public void onRollBusted(int playerId, String playerName, int[] dice) {

    }
}
