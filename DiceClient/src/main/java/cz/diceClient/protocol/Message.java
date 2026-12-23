package cz.diceClient.protocol;

/**
 * A decoded network message consisting of a type and delimiter-separated arguments.
 *
 * @param type protocol command name
 * @param args ordered payload fields
 */
public record Message(String type, String[] args) {
    /** Returns the requested argument, or an empty string when it is absent. */
    public String arg(int index) {
        return (args != null && index < args.length) ? args[index] : "";
    }
}
