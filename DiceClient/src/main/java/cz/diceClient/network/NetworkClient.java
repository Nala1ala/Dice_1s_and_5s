package cz.diceClient.network;

import cz.diceClient.Logger;
import cz.diceClient.model.LogLevel;

import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.*;
import java.util.concurrent.atomic.*;

/** Manages the TCP connection, message reader, and heartbeat lifecycle. */
public class NetworkClient {
    private static final int CONNECT_TIMEOUT_MS = 5000;
    private static final long PING_INTERVAL_SEC = 15;
    private static final long PONG_TIMEOUT_MS = 35_000;
    private static final int MAX_LINE_LENGTH = 2048;

    private final ServerConnection listener;
    private Logger logger;
    private final AtomicBoolean connected = new AtomicBoolean(false);
    private final AtomicLong lastPongTime = new AtomicLong(0);

    private Socket socket;
    private BufferedReader in;
    private PrintWriter out;
    private Thread readerThread;
    private ScheduledExecutorService heartbeatExecutor;

    public NetworkClient(ServerConnection listener, Logger logger) {
        this.listener = listener;
        this.logger = logger;
    }

    public void connect(String host, int port) throws IOException {
        if (connected.get()) {
            return;
        }

        socket = new Socket();
        socket.connect(new InetSocketAddress(host, port), CONNECT_TIMEOUT_MS);
        logger.writeLogMessage("TCP socket established to " + host + ":" + port, LogLevel.DEBUG);

        in = new BufferedReader(new InputStreamReader(socket.getInputStream(), StandardCharsets.UTF_8));
        out = new PrintWriter(new OutputStreamWriter(socket.getOutputStream(), StandardCharsets.UTF_8), false);

        connected.set(true);
        lastPongTime.set(System.currentTimeMillis());

        startReaderThread();
        startHeartbeat();

        listener.onConnected();
    }

    public synchronized void send(String rawMessage) {
        if (!connected.get() || out == null) {
            return;
        }
        // Protocol messages are terminated by a newline.
        out.print(rawMessage + "\n");
        out.flush();

        if (out.checkError()) {
            disconnect("Socket write failed");
        }
    }

    public void pongReceived() {
        lastPongTime.set(System.currentTimeMillis());
    }

    public boolean isConnected() {
        return connected.get();
    }

    private void startReaderThread() {
        readerThread = new Thread(() -> {
            try {
                String line;
                while (connected.get() && (line = readBoundedLine()) != null) {
                    if (line.isEmpty()) {
                        throw new IOException("Empty protocol line received");
                    }
                    // Any received message confirms that the connection is alive.
                    lastPongTime.set(System.currentTimeMillis());
                    listener.onMessageReceived(line);
                }
                if (connected.get()) {
                    disconnect("Server terminated connection (EOF)");
                }
            } catch (IOException e) {
                if (connected.get()) {
                    disconnect("Sudden disconnect: " + e.getMessage());
                }
            }
        }, "Network-Reader-Thread");
        readerThread.setDaemon(true);
        readerThread.start();
    }

    private void startHeartbeat() {
        heartbeatExecutor = Executors.newSingleThreadScheduledExecutor(r -> {
            Thread t = new Thread(r, "Heartbeat-Thread");
            t.setDaemon(true);
            return t;
        });

        heartbeatExecutor.scheduleAtFixedRate(() -> {
            if (!connected.get()) {
                return;
            }
            long elapsed = System.currentTimeMillis() - lastPongTime.get();
            if (elapsed > PONG_TIMEOUT_MS) {
                disconnect("Server not responding (PONG timeout)");
                return;
            }
            send("PING");
        }, PING_INTERVAL_SEC, PING_INTERVAL_SEC, TimeUnit.SECONDS);
    }

    public void disconnect(String reason) {
        // Only one caller performs cleanup and notifies the listener.
        if (!connected.compareAndSet(true, false)) {
            return;
        }

        if (heartbeatExecutor != null) {
            heartbeatExecutor.shutdownNow();
        }
        try {
            if (socket != null && !socket.isClosed()) {
                socket.close();
            }
        } catch (IOException ignored) {
            logger.writeLogMessage("Failed to close server socket: " + ignored.getMessage(), LogLevel.WARNING);
        }

        listener.onDisconnected(reason);
    }

    private String readBoundedLine() throws IOException {
        StringBuilder sb = new StringBuilder(128);
        int ch;
        while ((ch = in.read()) != -1) {
            if (ch == '\n') {
                return sb.toString();
            }
            if (ch == '\r') {
                continue;
            }
            // Zakáže nulové bajty a netisknutelné ASCII řídicí znaky
            if (ch < 0x20 || ch == 0x7F) {
                throw new IOException("Invalid control character: 0x" + Integer.toHexString(ch));
            }
            if (sb.length() >= MAX_LINE_LENGTH) {
                throw new IOException("Message exceeded max length (" + MAX_LINE_LENGTH + ")");
            }
            sb.append((char) ch);
        }

        // Stream skončil uprostřed rozčtené zprávy bez ukončovacího '\n'
        if (sb.length() > 0) {
            throw new IOException("Truncated message before EOF");
        }
        return null;
    }
}
