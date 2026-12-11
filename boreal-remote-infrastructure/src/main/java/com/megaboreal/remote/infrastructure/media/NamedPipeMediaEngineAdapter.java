package com.megaboreal.remote.infrastructure.media;

import com.megaboreal.remote.application.ports.MediaEnginePort;
import com.megaboreal.remote.domain.exception.DomainException;
import com.megaboreal.remote.domain.media.MediaStatus;
import com.megaboreal.remote.domain.media.StreamingConfiguration;
import com.megaboreal.remote.domain.media.AudioCodec;
import com.megaboreal.remote.domain.media.WebRtcSignal;
import com.megaboreal.remote.infrastructure.config.BorealProperties;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import tools.jackson.databind.JsonNode;
import tools.jackson.databind.ObjectMapper;
import tools.jackson.databind.node.ObjectNode;

import java.io.BufferedReader;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.io.PrintWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Consumer;

/**
 * Drives the native media engine process and its JSON-lines control protocol.
 * Uses two unidirectional named pipes derived from the configured base name:
 *   \\.\pipe\<name>-cmd  — Java writes commands, engine reads them
 *   \\.\pipe\<name>-evt  — engine writes replies/events, Java reads them
 * Splitting directions avoids the read/write serialization deadlock of a
 * single synchronous pipe handle. Media never crosses this channel — it moves
 * to WebRTC tracks inside the engine (Phase 5).
 */
public class NamedPipeMediaEngineAdapter implements MediaEnginePort, AutoCloseable {

    private static final Logger log = LoggerFactory.getLogger(NamedPipeMediaEngineAdapter.class);

    private static final int PROTOCOL_VERSION = 1;
    private static final long COMMAND_TIMEOUT_MS = 10_000;
    private static final int MAX_LINE_CHARS = 64 * 1024;

    private final BorealProperties.NativeEngine config;
    private final ObjectMapper mapper = new ObjectMapper();

    private final AtomicReference<Process> process = new AtomicReference<>();
    private final AtomicReference<MediaEngineStatus> status = new AtomicReference<>(
            new MediaEngineStatus(MediaStatus.IDLE, false, false, null));
    private final AtomicBoolean connected = new AtomicBoolean(false);
    private final AtomicBoolean shutdown = new AtomicBoolean(false);

    private final Map<String, CompletableFuture<JsonNode>> pending = new ConcurrentHashMap<>();
    private final ScheduledExecutorService watchdog =
            Executors.newSingleThreadScheduledExecutor(r -> {
                Thread t = new Thread(r, "media-engine-watchdog");
                t.setDaemon(true);
                return t;
            });

    private volatile PrintWriter cmdWriter;
    private volatile BufferedReader evtReader;
    private volatile FileInputStream evtStream;
    private volatile FileOutputStream cmdStream;
    private int restartAttempts = 0;
    private final AtomicReference<ObjectNode> lastPayload = new AtomicReference<>();
    private volatile Consumer<WebRtcSignal> signalListener;
    private volatile Consumer<String> frameListener;

    public NamedPipeMediaEngineAdapter(BorealProperties properties) {
        this.config = properties.getNativeEngine();
        watchdog.scheduleWithFixedDelay(this::watchdogTick, 5, 5, TimeUnit.SECONDS);
    }

    // ---- MediaEnginePort ----------------------------------------------------

    @Override
    public void start(StreamingConfiguration configuration) {
        ensureProcessRunning();
        ensureConnected();
        ObjectNode payload = configurationPayload(configuration);
        lastPayload.set(payload);
        JsonNode response = sendAndWait("START_STREAM", payload);
        applyStatus(response);
        restartAttempts = 0;
    }

    @Override
    public void stop() {
        if (connected.get()) {
            try {
                sendAndWait("STOP_STREAM", null);
            } catch (RuntimeException e) {
                log.warn("STOP_STREAM failed: {}", e.getMessage());
            }
        }
        Process p = process.get();
        if (p != null && p.isAlive()) {
            p.destroy();
        }
        status.set(new MediaEngineStatus(MediaStatus.STOPPED, false, false, null));
    }

    @Override
    public void restart(StreamingConfiguration configuration) {
        stop();
        start(configuration);
    }

    @Override
    public MediaEngineStatus status() {
        Process p = process.get();
        boolean alive = p != null && p.isAlive();
        MediaEngineStatus current = status.get();
        if (!alive && current.status() != MediaStatus.IDLE
                && current.status() != MediaStatus.STOPPED) {
            return new MediaEngineStatus(MediaStatus.FAILED, false, false,
                    "engine process not running");
        }
        return current;
    }

    // ---- Process + pipe lifecycle -------------------------------------------

    private void ensureProcessRunning() {
        Process p = process.get();
        if (p != null && p.isAlive()) {
            return;
        }
        Path exe = Path.of(config.getExecutable());
        if (!Files.isRegularFile(exe)) {
            throw new DomainException(
                    "Media engine executable not found: " + config.getExecutable());
        }
        try {
            List<String> command = new java.util.ArrayList<>();
            command.add(exe.toString());
            command.addAll(config.getArgs());
            command.add("--pipe=" + config.getPipeName());
            ProcessBuilder pb = new ProcessBuilder(command);
            pb.redirectErrorStream(true);
            pb.redirectOutput(ProcessBuilder.Redirect.INHERIT);
            Process started = pb.start();
            process.set(started);
            status.set(new MediaEngineStatus(MediaStatus.STARTING, false, false, null));
            log.info("Media engine started (pid {})", started.pid());
        } catch (IOException e) {
            throw new DomainException("Failed to start media engine", e);
        }
    }

    private String cmdPath() {
        return "\\\\.\\pipe\\" + config.getPipeName() + "-cmd";
    }

    private String evtPath() {
        return "\\\\.\\pipe\\" + config.getPipeName() + "-evt";
    }

    private void ensureConnected() {
        if (connected.get() && cmdWriter != null && evtReader != null) {
            return;
        }
        long timeoutMs = config.getStartupTimeoutSeconds() * 1000L;
        long deadline = System.currentTimeMillis() + timeoutMs;
        IOException last = null;
        while (System.currentTimeMillis() < deadline) {
            try {
                connectPipes();
                connected.set(true);
                log.info("Connected to media engine pipes {} / {}",
                        cmdPath(), evtPath());
                return;
            } catch (IOException e) {
                last = e;
                closePipes();
                sleep(150);
            }
        }
        connected.set(false);
        throw new DomainException("Timed out connecting to media engine pipes", last);
    }

    private void connectPipes() throws IOException {
        // Open event pipe first so replies are not missed once commands flow.
        FileInputStream evt = new FileInputStream(evtPath());
        BufferedReader reader = new BufferedReader(
                new InputStreamReader(evt, StandardCharsets.UTF_8), MAX_LINE_CHARS);
        FileOutputStream cmd = new FileOutputStream(cmdPath());
        PrintWriter writer = new PrintWriter(new OutputStreamWriter(
                cmd, StandardCharsets.UTF_8), false);
        this.evtStream = evt;
        this.evtReader = reader;
        this.cmdStream = cmd;
        this.cmdWriter = writer;
        Thread readerThread = new Thread(this::readLoop, "media-engine-reader");
        readerThread.setDaemon(true);
        readerThread.start();
    }

    private void readLoop() {
        try {
            String line;
            while (!shutdown.get() && (line = evtReader.readLine()) != null) {
                handleLine(line);
            }
        } catch (IOException | RuntimeException e) {
            if (!shutdown.get()) {
                log.debug("Engine event pipe closed: {}", e.getMessage());
            }
        } finally {
            connected.set(false);
        }
    }

    private void handleLine(String line) {
        // DEV-ONLY MJPEG frames bypass JSON parsing entirely.
        if (line.startsWith("MJPEG ")) {
            Consumer<String> listener = frameListener;
            if (listener != null) {
                listener.accept(line.substring(6));
            }
            return;
        }
        try {
            JsonNode msg = mapper.readTree(line);
            String requestId = msg.path("requestId").asText("");
            CompletableFuture<JsonNode> future = pending.remove(requestId);
            if (future != null) {
                future.complete(msg);
                return;
            }
            if ("ENGINE_STATUS".equals(msg.path("type").asText())) {
                applyStatus(msg);
                return;
            }
            if ("WEBRTC_EVENT".equals(msg.path("type").asText())) {
                Consumer<WebRtcSignal> listener = signalListener;
                if (listener != null) {
                    JsonNode p = msg.path("payload");
                    listener.accept(new WebRtcSignal(
                            p.path("kind").asText(""),
                            p.path("sdp").asText(null),
                            p.path("candidate").asText(null),
                            p.path("sdpMid").asText(null),
                            p.hasNonNull("sdpMLineIndex")
                                    ? p.path("sdpMLineIndex").asInt() : null));
                }
            }
        } catch (Exception e) {
            log.debug("Ignoring malformed engine message: {}", line);
        }
    }

    @Override
    public void sendSignal(WebRtcSignal signal) {
        PrintWriter writer = cmdWriter;
        if (!connected.get() || writer == null) {
            log.debug("Dropping WebRTC signal, engine pipe not connected");
            return;
        }
        ObjectNode payload = mapper.createObjectNode();
        payload.put("kind", signal.kind());
        if (signal.sdp() != null) payload.put("sdp", signal.sdp());
        if (signal.candidate() != null) payload.put("candidate", signal.candidate());
        if (signal.sdpMid() != null) payload.put("sdpMid", signal.sdpMid());
        if (signal.sdpMLineIndex() != null) {
            payload.put("sdpMLineIndex", signal.sdpMLineIndex());
        }
        ObjectNode msg = mapper.createObjectNode();
        msg.put("protocolVersion", PROTOCOL_VERSION);
        msg.put("requestId", "");
        msg.put("type", "SIGNAL");
        msg.set("payload", payload);
        synchronized (this) {
            try {
                writer.println(mapper.writeValueAsString(msg));
                writer.flush();
            } catch (RuntimeException e) {
                log.debug("Failed to write WebRTC signal: {}", e.getMessage());
            }
        }
    }

    @Override
    public void setResolution(int width, int height, long videoBitrateBps) {
        ObjectNode payload = mapper.createObjectNode();
        payload.put("width", width);
        payload.put("height", height);
        if (videoBitrateBps > 0) {
            payload.put("videoBitrate", videoBitrateBps);
        }
        JsonNode response = sendAndWait("SET_RESOLUTION", payload);
        applyStatus(response);
        // Keep the watchdog restart payload in sync with the live setting.
        ObjectNode last = lastPayload.get();
        if (last != null) {
            last.put("width", width);
            last.put("height", height);
            if (videoBitrateBps > 0) {
                last.put("videoBitrate", videoBitrateBps);
            }
        }
    }

    @Override
    public void setAudioEnabled(boolean enabled) {
        ObjectNode payload = mapper.createObjectNode();
        payload.put("audioEnabled", enabled);
        JsonNode response = sendAndWait("SET_AUDIO_ENABLED", payload);
        applyStatus(response);
        ObjectNode last = lastPayload.get();
        if (last != null) {
            last.put("audioEnabled", enabled);
        }
    }

    @Override
    public void setSignalListener(Consumer<WebRtcSignal> listener) {
        this.signalListener = listener;
    }

    @Override
    public void setFrameListener(Consumer<String> listener) {
        this.frameListener = listener;
    }

    // ---- Commands ------------------------------------------------------------

    private JsonNode sendAndWait(String type, ObjectNode payload) {
        PrintWriter writer = cmdWriter;
        if (!connected.get() || writer == null) {
            throw new DomainException("Media engine pipe not connected");
        }
        String requestId = UUID.randomUUID().toString();
        CompletableFuture<JsonNode> future = new CompletableFuture<>();
        pending.put(requestId, future);

        ObjectNode msg = mapper.createObjectNode();
        msg.put("protocolVersion", PROTOCOL_VERSION);
        msg.put("requestId", requestId);
        msg.put("type", type);
        if (payload != null) {
            msg.set("payload", payload);
        }
        synchronized (this) {
            try {
                writer.println(mapper.writeValueAsString(msg));
                writer.flush();
            } catch (RuntimeException e) {
                pending.remove(requestId);
                connected.set(false);
                throw new DomainException("Failed to write to media engine pipe", e);
            }
        }
        try {
            return future.get(COMMAND_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        } catch (TimeoutException e) {
            pending.remove(requestId);
            throw new DomainException("Media engine command timed out: " + type);
        } catch (Exception e) {
            throw new DomainException("Media engine command failed: " + type, e);
        }
    }

    private ObjectNode configurationPayload(StreamingConfiguration c) {
        ObjectNode p = mapper.createObjectNode();
        p.put("width", c.width());
        p.put("height", c.height());
        p.put("fps", c.fps());
        p.put("videoCodec", c.videoCodec().name());
        p.put("videoBitrate", c.videoBitrate());
        p.put("audioEnabled", c.audioEnabled());
        p.put("audioCodec", c.audioCodec() != null ? c.audioCodec().name() : AudioCodec.OPUS.name());
        p.put("audioChannels", c.audioChannels());
        p.put("audioSampleRate", c.audioSampleRate());
        return p;
    }

    private void applyStatus(JsonNode msg) {
        JsonNode p = msg.path("payload");
        MediaStatus ms = switch (p.path("status").asText("IDLE")) {
            case "RUNNING" -> MediaStatus.RUNNING;
            case "STARTING" -> MediaStatus.STARTING;
            case "STOPPING" -> MediaStatus.STOPPING;
            case "STOPPED" -> MediaStatus.STOPPED;
            case "FAILED" -> MediaStatus.FAILED;
            default -> MediaStatus.IDLE;
        };
        status.set(new MediaEngineStatus(
                ms,
                p.path("video").asBoolean(false),
                p.path("audio").asBoolean(false),
                p.path("lastError").asText(null)));
    }

    // ---- Watchdog ------------------------------------------------------------

    private void watchdogTick() {
        if (shutdown.get()) return;
        Process p = process.get();
        boolean alive = p != null && p.isAlive();
        MediaEngineStatus s = status.get();
        boolean wantsStreaming = s.status() == MediaStatus.RUNNING
                || s.status() == MediaStatus.STARTING;

        if (!alive && wantsStreaming) {
            log.warn("Media engine process died while streaming");
            connected.set(false);
            status.set(new MediaEngineStatus(MediaStatus.FAILED, false, false,
                    "engine process exited"));
        }
        if (alive && !connected.get() && wantsStreaming) {
            try {
                ensureConnected();
            } catch (RuntimeException e) {
                log.warn("Pipe reconnect failed: {}", e.getMessage());
            }
        }
        if (restartAttempts < 3 && wantsStreaming && !alive) {
            restartAttempts++;
            try {
                ensureProcessRunning();
                ensureConnected();
                ObjectNode payload = lastPayload.get();
                sendAndWait("START_STREAM", payload != null
                        ? payload : configurationPayload(StreamingConfiguration.defaults1080p30()));
                restartAttempts = 0;
            } catch (RuntimeException e) {
                log.warn("Engine restart attempt {} failed: {}", restartAttempts, e.getMessage());
            }
        }
    }

    private void closePipes() {
        try { if (evtReader != null) evtReader.close(); } catch (IOException ignored) {}
        try { if (cmdWriter != null) cmdWriter.close(); } catch (Exception ignored) {}
        try { if (evtStream != null) evtStream.close(); } catch (IOException ignored) {}
        try { if (cmdStream != null) cmdStream.close(); } catch (IOException ignored) {}
        evtReader = null;
        cmdWriter = null;
        evtStream = null;
        cmdStream = null;
        connected.set(false);
    }

    private static void sleep(long ms) {
        try {
            Thread.sleep(ms);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }

    @Override
    public void close() {
        watchdog.shutdownNow();
        try {
            if (connected.get()) {
                sendAndWait("SHUTDOWN", null);
            }
        } catch (RuntimeException ignored) {
        }
        shutdown.set(true);
        closePipes();
        Process p = process.get();
        if (p != null && p.isAlive()) {
            p.destroy();
        }
    }
}
