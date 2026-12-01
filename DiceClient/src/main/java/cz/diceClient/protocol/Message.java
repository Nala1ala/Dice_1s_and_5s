package cz.diceClient.protocol;

// Represents a network message
public record Message(String type, String[] args) {
    public String arg(int index) {
        return (args != null && index < args.length) ? args[index] : "";
    }
}
