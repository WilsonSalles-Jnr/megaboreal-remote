// Fake media engine for development/testing the Java IPC adapter.
// Speaks the same JSON-lines protocol as boreal-media-engine.exe over two
// unidirectional named pipes derived from --pipe=<base>:
//   \\.\pipe\<base>-cmd  — engine reads commands (Java writes)
//   \\.\pipe\<base>-evt  — engine writes replies/events (Java reads)
//
// Usage: node fake-engine.js --pipe=boreal-remote-media

const net = require("net");

const pipeArg = process.argv.find((a) => a.startsWith("--pipe="));
const base = pipeArg ? pipeArg.slice(7) : "boreal-remote-media-test";
const cmdPath = `\\\\.\\pipe\\${base}-cmd`;
const evtPath = `\\\\.\\pipe\\${base}-evt`;

let state = "IDLE";
let evtSocket = null;
let statsInterval = null;

function send(msg) {
    if (evtSocket && !evtSocket.destroyed) {
        evtSocket.write(JSON.stringify(msg) + "\n");
    }
}

function reply(requestId, payload) {
    send({ protocolVersion: 1, requestId, type: "ENGINE_STATUS", payload });
}

function startStats(payload) {
    if (statsInterval) clearInterval(statsInterval);
    statsInterval = setInterval(() => {
        send({
            protocolVersion: 1, requestId: "", type: "ENGINE_STATUS",
            payload: {
                status: "RUNNING", video: true, audio: false,
                captureFps: 30.0, encodedFps: 30.0,
                videoBitrate: payload.videoBitrate ?? 6000000,
                lastError: null,
            },
        });
    }, 1000);
}

function handle(line) {
    let msg;
    try {
        msg = JSON.parse(line);
    } catch {
        send({
            protocolVersion: 1, requestId: "", type: "ERROR",
            payload: { error: "invalid JSON" },
        });
        return;
    }
    const { requestId = "", type, payload = {} } = msg;
    console.log(`[fake-engine] ${type}`);

    switch (type) {
        case "START_STREAM":
            state = "RUNNING";
            reply(requestId, {
                status: "RUNNING", video: true, audio: false,
                captureFps: 30.0, encodedFps: 30.0,
                videoBitrate: payload.videoBitrate ?? 6000000,
                lastError: null,
            });
            startStats(payload);
            break;
        case "STOP_STREAM":
            state = "STOPPED";
            if (statsInterval) { clearInterval(statsInterval); statsInterval = null; }
            reply(requestId, {
                status: "STOPPED", video: false, audio: false,
                captureFps: 0, encodedFps: 0, videoBitrate: 0, lastError: null,
            });
            break;
        case "GET_STATUS":
            reply(requestId, {
                status: state, video: state === "RUNNING",
                audio: false, captureFps: 0, encodedFps: 0,
                videoBitrate: 0, lastError: null,
            });
            break;
        case "SET_BITRATE":
            reply(requestId, {
                status: state, video: state === "RUNNING",
                audio: false, captureFps: 30, encodedFps: 30,
                videoBitrate: payload.videoBitrate ?? 0, lastError: null,
            });
            break;
        case "SIGNAL":
            // Fake engine has no real WebRTC stack; report failure so the
            // client-side signaling path can be exercised end to end.
            console.log(`[fake-engine] SIGNAL ${payload.kind} (no real WebRTC)`);
            send({
                protocolVersion: 1, requestId: "", type: "WEBRTC_EVENT",
                payload: { kind: "FAILED", detail: "fake engine has no WebRTC stack" },
            });
            break;
        case "SHUTDOWN":
            reply(requestId, {
                status: "STOPPED", video: false, audio: false,
                captureFps: 0, encodedFps: 0, videoBitrate: 0, lastError: null,
            });
            setTimeout(() => process.exit(0), 100);
            break;
        default:
            send({
                protocolVersion: 1, requestId, type: "ERROR",
                payload: { error: `unknown type ${type}` },
            });
    }
}

// Command pipe: engine side reads commands from Java.
const cmdServer = net.createServer((socket) => {
    console.log(`[fake-engine] cmd client connected on ${cmdPath}`);
    let buffer = "";
    socket.on("data", (chunk) => {
        buffer += chunk.toString("utf8");
        let idx;
        while ((idx = buffer.indexOf("\n")) >= 0) {
            const line = buffer.slice(0, idx).trim();
            buffer = buffer.slice(idx + 1);
            if (line) handle(line);
        }
    });
    socket.on("close", () => console.log("[fake-engine] cmd client disconnected"));
    socket.on("error", () => {});
});
cmdServer.listen(cmdPath, () => {
    console.log(`[fake-engine] listening on ${cmdPath}`);
});

// Event pipe: engine side writes replies/events to Java.
const evtServer = net.createServer((socket) => {
    console.log(`[fake-engine] evt client connected on ${evtPath}`);
    evtSocket = socket;
    socket.on("close", () => {
        evtSocket = null;
        console.log("[fake-engine] evt client disconnected");
    });
    socket.on("error", () => {});
});
evtServer.listen(evtPath, () => {
    console.log(`[fake-engine] listening on ${evtPath}`);
});
