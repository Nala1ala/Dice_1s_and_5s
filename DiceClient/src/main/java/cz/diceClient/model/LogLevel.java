package cz.diceClient.model;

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
