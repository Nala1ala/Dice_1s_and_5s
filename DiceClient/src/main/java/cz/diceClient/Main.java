package cz.diceClient;

import cz.diceClient.model.LogLevel;
import cz.diceClient.ui.ClientFrame;

import javax.swing.*;

/**
 * Application entry point for the Farkle Swing GUI client.
 * Initializes logging and creates Swing components on the Event Dispatch Thread.
 */
public class Main {
    /**
     * Configures the client logger and starts the Swing application.
     *
     * @param args command-line arguments; {@code --debug} enables debug logging
     */
    public static void main(String[] args) {
        Logger logger = new Logger();
        boolean debug = hasArg(args, "--debug");
        logger.setMinLevel(debug ? LogLevel.DEBUG : LogLevel.INFO);
        logger.writeLogMessage("Starting Farkle GUI client", LogLevel.INFO);

        // Always create and show Swing components on the Event Dispatch Thread (EDT)
        SwingUtilities.invokeLater(() -> {
            try {
                UIManager.setLookAndFeel(UIManager.getSystemLookAndFeelClassName());
            } catch (Exception ignored) {
                // Fall back to default cross-platform Look & Feel
            }

            ClientFrame frame = new ClientFrame(logger);
            frame.setVisible(true);
        });
    }

    /** Checks command-line flags without requiring a particular letter case. */
    private static boolean hasArg(String[] args, String target) {
        for (String arg : args) {
            if (target.equalsIgnoreCase(arg)) {
                return true;
            }
        }
        return false;
    }
}
