package cz.diceClient.protocol;

public final class MessageProcessor {
    private static String DELIMITER = "|";
    private static  String DELIMITER_REGEX = "\\|";

    private MessageProcessor() {
    }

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

    public static String createMessage(String type, String[] args) {
        if (args == null || args.length == 0) {
            return type;
        }

        System.out.println(type + DELIMITER + String.join(DELIMITER, args));
        return  type + DELIMITER + String.join(DELIMITER, args);
    }
}
