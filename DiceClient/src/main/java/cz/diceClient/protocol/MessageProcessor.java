package cz.diceClient.protocol;

/** Encodes and decodes the delimiter-separated wire protocol. */
public final class MessageProcessor {
    private static final String DELIMITER = "|";
    private static final String DELIMITER_REGEX = "\\|";

    private MessageProcessor() {
    }

    /** Parses one wire line while preserving empty trailing arguments. */
    public static Message process(String rawMessage) {
        if (rawMessage == null || rawMessage.isBlank()) {
            return null;
        }

        String[] parts = rawMessage.split(DELIMITER_REGEX, -1);
        String type = parts[0];
        String[] args = new String[parts.length - 1];
        System.arraycopy(parts, 1, args, 0, args.length);

        return new Message(type, args);
    }

    /** Joins a message type and arguments using the protocol delimiter. */
    public static String createMessage(String type, String[] args) {
        if (args == null || args.length == 0) {
            return type;
        }

        return  type + DELIMITER + String.join(DELIMITER, args);
    }
}
