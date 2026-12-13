package cz.diceClient;

import cz.diceClient.model.LogLevel;

import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStreamWriter;
import java.io.PrintWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.LocalDateTime;
import java.time.format.DateTimeFormatter;

public class Logger {
    private static final DateTimeFormatter FILE_TIMESTAMP_FORMAT =
            DateTimeFormatter.ofPattern("yyyy-MM-dd_HH-mm-ss");
    private static final DateTimeFormatter MSG_TIMESTAMP_FORMAT =
            DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss");

    private final String logFilename;
    private LogLevel minLevel;

    /** Creates a new log file formatted as ClientLog_yyyy-MM-dd_HH-mm-ss.txt */
    public Logger() {
        this(generateLogFilename());
    }

    public Logger(String filename) {
        this.logFilename = filename;
        createEmptyLogFile();
    }

    public static String generateLogFilename() {
        String timestamp = LocalDateTime.now().format(FILE_TIMESTAMP_FORMAT);
        return "ClientLog_" + timestamp + ".txt";
    }

    private void createEmptyLogFile() {
        if (logFilename == null) {
            return;
        }
        try {
            Path path = Path.of(logFilename);
            if (Files.notExists(path)) {
                Files.createFile(path);
            }
        } catch (IOException e) {
            System.err.println("Failed to create log file: " + e.getMessage());
        }
    }

    public synchronized void setMinLevel(LogLevel minLevel) {
        this.minLevel = minLevel;
    }

    public synchronized void writeLogMessage(String message, LogLevel level) {
        if (logFilename == null || message == null || level == null) {
            return;
        }
        if (minLevel != null && level.ordinal() < minLevel.ordinal()) {
            return;
        }

        String timestamp = LocalDateTime.now().format(MSG_TIMESTAMP_FORMAT);

        try (PrintWriter out = new PrintWriter(
                new OutputStreamWriter(new FileOutputStream(logFilename, true), StandardCharsets.UTF_8))) {
            out.printf("[%s] [%s] %s%n", timestamp, level.getLevelName(), message);
        } catch (IOException e) {
            System.err.println("Error while writing into log file: " + e.getMessage());
        }
    }

    public void logf(LogLevel level, String format, Object... args) {
        writeLogMessage(String.format(format, args), level);
    }
}