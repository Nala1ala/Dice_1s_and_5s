package cz.diceClient.network;

import cz.diceClient.Logger;
import cz.diceClient.model.LogLevel;

import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.*;
import java.util.concurrent.atomic.*;

/**
 * Owns the TCP socket and its reader and heartbeat tasks.
 * Socket identity checks prevent callbacks from an old connection affecting a replacement.
 */
public class NetworkClient {
    private static final int CONNECT_TIMEOUT_MS = 5000;
    private static final long PING_INTERVAL_SEC = 15;
    private static final long PONG_TIMEOUT_MS = 35_000;
    private static final int MAX_LINE_LENGTH = 2048;

    private final ServerConnection listener;
    private Logger logger;
    private final Object lifecycleLock = new Object();
    private final Object writeLock = new Object();
    private final AtomicBoolean connected = new AtomicBoolean(false);
    private final AtomicLong lastPongTime = new AtomicLong(0);

    private Socket socket;
    private BufferedReader in;
    private PrintWriter out;
    private Thread readerThread;
    private ScheduledExecutorService heartbeatExecutor;

    /**
     * Creates a network coordinator without opening a socket.
     *
     * @param listener callback owner for connection and protocol events
     * @param logger synchronized application logger
     */
    public NetworkClient(ServerConnection listener, Logger logger) {
        this.listener = listener;
        this.logger = logger;
    }

    /** Opens the socket and starts background tasks only after notifying the listener. */
    public void connect(String host, int port) throws IOException {
        if (connected.get()) {
            return;
        }

        Socket newSocket = new Socket();
        BufferedReader newIn;
        PrintWriter newOut;
        try {
            newSocket.connect(new InetSocketAddress(host, port), CONNECT_TIMEOUT_MS);
            logger.writeLogMessage("TCP socket established to " + host + ":" + port, LogLevel.DEBUG);
            newIn = new BufferedReader(new InputStreamReader(newSocket.getInputStream(), StandardCharsets.UTF_8));
            newOut = new PrintWriter(new OutputStreamWriter(newSocket.getOutputStream(), StandardCharsets.UTF_8), false);
        } catch (IOException e) {
            closeQuietly(newSocket);
            throw e;
        }
        boolean alreadyConnected = false;
        synchronized (lifecycleLock) {
            if (connected.get()) {
                alreadyConnected = true;
            } else {
                socket = newSocket;
                in = newIn;
                out = newOut;
                connected.set(true);
                lastPongTime.set(System.currentTimeMillis());
            }
        }
        if (alreadyConnected) {
            closeQuietly(newSocket);
            return;
        }

        // Notify listener before starting the reader/heartbeat so onConnected()
        // always precedes onMessageReceived() and onDisconnected().
        listener.onConnected();

        synchronized (lifecycleLock) {
            if (!connected.get() || socket != newSocket) {
                return;
            }
            startHeartbeatLocked(newSocket);
            startReaderThreadLocked(newSocket, newIn);
        }
    }

    /** Sends one protocol message over the current connection. */
    public void send(String rawMessage) {
        sendInternal(rawMessage, null);
    }

    private void sendInternal(String rawMessage, Socket expectedSocket) {
        // Serialize writes so PING and user actions cannot interleave individual protocol frames.
        Socket currentSocket;
        boolean writeFailed;
        synchronized (writeLock) {
            PrintWriter currentOut;
            synchronized (lifecycleLock) {
                if (!connected.get() || out == null || (expectedSocket != null && socket != expectedSocket)) {
                    return;
                }
                currentOut = out;
                currentSocket = socket;
            }
            // Protocol messages are terminated by a newline.
            currentOut.print(rawMessage + "\n");
            currentOut.flush();
            writeFailed = currentOut.checkError();
        }

        if (writeFailed) {
            disconnect("Socket write failed", currentSocket);
        }
    }

    public void pongReceived() {
        lastPongTime.set(System.currentTimeMillis());
    }

    /** Reports whether a socket is currently marked as connected. */
    public boolean isConnected() {
        return connected.get();
    }

    private boolean isCurrentConnection(Socket connSocket) {
        synchronized (lifecycleLock) {
            return connected.get() && socket == connSocket;
        }
    }

    /**
     * Starts the bounded reader loop for one accepted socket.
     * The socket identity check prevents an old reader from closing a replacement connection.
     */
    private void startReaderThreadLocked(Socket connSocket, BufferedReader connIn) {
        Thread thread = new Thread(() -> {
            try {
                String line;
                while (isCurrentConnection(connSocket) && (line = readBoundedLine(connIn)) != null) {
                    if (line.isEmpty()) {
                        throw new IOException("Empty protocol line received");
                    }
                    if (!isCurrentConnection(connSocket)) {
                        return;
                    }
                    // Any received message confirms that the connection is alive.
                    lastPongTime.set(System.currentTimeMillis());
                    listener.onMessageReceived(line);
                }
                disconnect("Server terminated connection (EOF)", connSocket);
            } catch (IOException e) {
                disconnect("Sudden disconnect: " + e.getMessage(), connSocket);
            }
        }, "Network-Reader-Thread");
        thread.setDaemon(true);
        thread.start();
    }

    /**
     * Starts periodic PING transmission and PONG timeout checking.
     * Any received protocol frame refreshes the same activity timestamp.
     */
    private void startHeartbeatLocked(Socket connSocket) {
        stopHeartbeatLocked();
        ScheduledExecutorService executor = Executors.newSingleThreadScheduledExecutor(r -> {
            Thread t = new Thread(r, "Heartbeat-Thread");
            t.setDaemon(true);
            return t;
        });
        heartbeatExecutor = executor;

        executor.scheduleAtFixedRate(() -> {
            if (!isCurrentConnection(connSocket)) {
                return;
            }
            long elapsed = System.currentTimeMillis() - lastPongTime.get();
            if (elapsed > PONG_TIMEOUT_MS) {
                disconnect("Server not responding (PONG timeout)", connSocket);
                return;
            }
            sendInternal("PING", connSocket);
        }, PING_INTERVAL_SEC, PING_INTERVAL_SEC, TimeUnit.SECONDS);
    }

    private void stopHeartbeatLocked() {
        if (heartbeatExecutor != null) {
            heartbeatExecutor.shutdownNow();
            heartbeatExecutor = null;
        }
    }

    /**
     * Closes the active socket and notifies the controller.
     *
     * @param reason human-readable disconnect reason shown by the UI
     */
    public void disconnect(String reason) {
        disconnect(reason, null);
    }

    private void disconnect(String reason, Socket expectedSocket) {
        Socket socketToClose;
        synchronized (lifecycleLock) {
            if (!connected.get() || (expectedSocket != null && socket != expectedSocket)) {
                return;
            }
            connected.set(false);
            stopHeartbeatLocked();
            socketToClose = socket;
            socket = null;
            in = null;
            out = null;
        }

        closeQuietly(socketToClose);
        listener.onDisconnected(reason);
    }

    private void closeQuietly(Socket s) {
        if (s == null || s.isClosed()) {
            return;
        }
        try {
            s.close();
        } catch (IOException ignored) {
            logger.writeLogMessage("Failed to close server socket: " + ignored.getMessage(), LogLevel.WARNING);
        }
    }

    /** Reads one newline-terminated protocol line and enforces the wire input limits. */
    private String readBoundedLine(BufferedReader reader) throws IOException {
        StringBuilder sb = new StringBuilder(128);
        int ch;
        while ((ch = reader.read()) != -1) {
            if (ch == '\n') {
                return sb.toString();
            }
            if (ch == '\r') {
                continue;
            }
            // Reject NUL bytes and non-printable ASCII control characters.
            if (ch < 0x20 || ch == 0x7F) {
                throw new IOException("Invalid control character: 0x" + Integer.toHexString(ch));
            }
            if (sb.length() >= MAX_LINE_LENGTH) {
                throw new IOException("Message exceeded max length (" + MAX_LINE_LENGTH + ")");
            }
            sb.append((char) ch);
        }

        // The stream ended in the middle of a frame without a terminating '\n'.
        if (sb.length() > 0) {
            throw new IOException("Truncated message before EOF");
        }
        return null;
    }
}
