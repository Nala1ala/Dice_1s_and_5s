package cz.diceClient.model;

/** Severity labels used to filter and format client log entries. */
public enum LogLevel {
    DEBUG("DEBUG"),
    INFO ("INFO"),
    WARNING ("WARNING"),
    ERROR ("ERROR");

    private final String levelName;

    LogLevel(String levelName) {
        this.levelName = levelName;
    }

    public String getLevelName() {
        return levelName;
    }
}
