const DEADZONE = 0.18;
const MOUSE_SPEED = 22;   // pixels per frame at full deflection
const SCROLL_SPEED = 6;   // scroll units per frame
const PROTOCOL_VERSION = 1;

const els = {
    connStatus: document.getElementById("connStatus"),
    screenMessage: document.getElementById("screenMessage"),
    remoteVideo: document.getElementById("remoteVideo"),
    remoteAudio: document.getElementById("remoteAudio"),
    mjpegCanvas: document.getElementById("mjpegCanvas"),
    gamepadStatus: document.getElementById("gamepadStatus"),
    sessionInfo: document.getElementById("sessionInfo"),
    btnEnd: document.getElementById("btnEnd"),
    appList: document.getElementById("appList"),
    lastEvent: document.getElementById("lastEvent"),
};

let ws = null;
let sessionId = null;
let sessionActive = false;
let pc = null; // RTCPeerConnection
const pressedState = new Map(); // "type:detail" -> true

function setStatus(text, tone) {
    els.connStatus.textContent = text;
    els.connStatus.className = `remote__status remote__status--${tone}`;
}

function send(type, payload) {
    if (!ws || ws.readyState !== WebSocket.OPEN) return;
    ws.send(JSON.stringify({
        version: PROTOCOL_VERSION,
        type,
        sessionId,
        payload,
    }));
    els.lastEvent.textContent = `${type} · ${new Date().toLocaleTimeString("pt-BR")}`;
}

function releaseAll() {
    send("RELEASE_ALL", {});
    pressedState.clear();
}

// --- Session + WebSocket ---------------------------------------------------

async function startSession() {
    try {
        const res = await fetch("/api/v1/sessions", { method: "POST" });
        if (res.status === 409) {
            setStatus("Sessão ocupada", "err");
            els.screenMessage.textContent = "O computador já está sendo controlado.";
            return;
        }
        if (!res.ok) throw new Error(`HTTP ${res.status}`);
        const data = await res.json();
        sessionId = data.sessionId;
        els.sessionInfo.textContent = sessionId.slice(0, 8) + "…";
        sessionActive = true;
        connectWs();
        loadApplications();
    } catch (err) {
        setStatus("Erro", "err");
        els.screenMessage.textContent = "Não foi possível iniciar a sessão.";
    }
}

function connectWs() {
    const proto = location.protocol === "https:" ? "wss" : "ws";
    ws = new WebSocket(`${proto}://${location.host}/ws/remote?sessionId=${sessionId}`);

    ws.onopen = () => {
        setStatus("Conectado", "on");
        els.screenMessage.textContent =
            "Sessão ativa. Use o controle: analógico esquerdo move o cursor, A/B clicam, X=Enter, Y=Esc, LB=Alt+Tab, RB=Win+Tab.";
        startWebRtc();
    };
    ws.onclose = () => {
        setStatus("Desconectado", "off");
        releaseAll();
        teardownWebRtc();
        if (sessionActive) {
            els.screenMessage.textContent = "Conexão perdida. As entradas foram liberadas.";
        }
    };
    ws.onerror = () => setStatus("Erro WS", "err");
    ws.onmessage = async (e) => {
        // DEV-ONLY: binary messages are JPEG frames from the engine's MJPEG
        // debug mode. Draw them to the canvas until WebRTC video arrives.
        if (e.data instanceof Blob) {
            try {
                const bmp = await createImageBitmap(e.data);
                const ctx = els.mjpegCanvas.getContext("2d");
                if (els.mjpegCanvas.width !== bmp.width ||
                    els.mjpegCanvas.height !== bmp.height) {
                    els.mjpegCanvas.width = bmp.width;
                    els.mjpegCanvas.height = bmp.height;
                }
                ctx.drawImage(bmp, 0, 0);
                bmp.close();
                els.mjpegCanvas.classList.add("active");
                els.screenMessage.textContent = "";
            } catch { /* drop corrupt frame */ }
            return;
        }
        try {
            const msg = JSON.parse(e.data);
            if (msg.type === "ERROR") {
                els.lastEvent.textContent = `Erro: ${msg.payload?.detail ?? "desconhecido"}`;
            } else if (msg.type === "WEBRTC_SIGNAL") {
                handleEngineSignal(msg.payload);
            }
        } catch { /* ignore */ }
    };
}

// --- WebRTC ---------------------------------------------------------------
// The remote client is the offerer (recvonly); the native engine answers
// with the captured desktop video and loopback audio tracks.

function sendSignal(kind, extra = {}) {
    send("WEBRTC_SIGNAL", { kind, ...extra });
}

async function startWebRtc() {
    if (pc || typeof RTCPeerConnection === "undefined") return;
    try {
        pc = new RTCPeerConnection({ iceServers: [] }); // LAN host candidates only

        pc.ontrack = (event) => {
            // Transceivers created via addTransceiver() have no associated
            // MediaStream, so event.streams may be empty — build one from the
            // track or the <video> element stays black even with media flowing.
            const stream = event.streams[0] || new MediaStream([event.track]);
            if (event.track.kind === "video") {
                els.mjpegCanvas.classList.remove("active");
                els.remoteVideo.srcObject = stream;
                els.remoteVideo.play().catch(() => {});
                els.screenMessage.textContent = "";
            } else if (event.track.kind === "audio") {
                els.remoteAudio.srcObject = stream;
                els.remoteAudio.play().catch(() => {});
            }
        };
        pc.onicecandidate = (event) => {
            if (event.candidate) {
                sendSignal("ICE", {
                    candidate: event.candidate.candidate,
                    sdpMid: event.candidate.sdpMid,
                    sdpMLineIndex: event.candidate.sdpMLineIndex,
                });
            }
        };
        pc.onconnectionstatechange = () => {
            els.lastEvent.textContent = `WebRTC: ${pc.connectionState}`;
            if (pc.connectionState === "connected") {
                els.screenMessage.textContent = "";
            }
        };

        // recvonly: we only consume the host's media
        pc.addTransceiver("video", { direction: "recvonly" });
        pc.addTransceiver("audio", { direction: "recvonly" });

        const offer = await pc.createOffer();
        await pc.setLocalDescription(offer);
        sendSignal("OFFER", { sdp: offer.sdp });
    } catch (err) {
        els.lastEvent.textContent = `WebRTC falhou: ${err.message}`;
        pc = null;
    }
}

async function handleEngineSignal(p) {
    if (!pc) return;
    try {
        if (p.kind === "ANSWER" && p.sdp) {
            await pc.setRemoteDescription({ type: "answer", sdp: p.sdp });
        } else if (p.kind === "ICE" && p.candidate) {
            await pc.addIceCandidate({
                candidate: p.candidate,
                sdpMid: p.sdpMid,
                sdpMLineIndex: p.sdpMLineIndex,
            });
        } else if (p.kind === "FAILED") {
            els.lastEvent.textContent = "Engine WebRTC falhou";
        }
    } catch (err) {
        els.lastEvent.textContent = `Sinalização: ${err.message}`;
    }
}

function teardownWebRtc() {
    if (pc) {
        pc.close();
        pc = null;
    }
    els.remoteVideo.srcObject = null;
    els.remoteAudio.srcObject = null;
}

async function endSession() {
    releaseAll();
    teardownWebRtc();
    sessionActive = false;
    try {
        await fetch("/api/v1/sessions/current", { method: "DELETE" });
    } catch { /* best effort */ }
    if (ws) ws.close();
    setStatus("Encerrada", "off");
    els.screenMessage.textContent = "Sessão encerrada.";
}

// --- Applications ----------------------------------------------------------

async function loadApplications() {
    try {
        const res = await fetch("/api/v1/applications");
        const apps = await res.json();
        els.appList.innerHTML = "";
        for (const app of apps) {
            const li = document.createElement("li");
            const btn = document.createElement("button");
            btn.textContent = app.name;
            btn.disabled = !app.enabled;
            btn.addEventListener("click", async () => {
                await fetch(`/api/v1/applications/${app.id}/launch`, { method: "POST" });
                els.lastEvent.textContent = `Lançando ${app.name}`;
            });
            li.appendChild(btn);
            els.appList.appendChild(li);
        }
    } catch { /* launcher unavailable */ }
}

// --- Gamepad → commands ----------------------------------------------------

function axisValue(v) {
    return Math.abs(v) < DEADZONE ? 0 : v;
}

function sendEdge(key, type, payload) {
    const was = pressedState.get(key) ?? false;
    if (was !== payload.pressed) {
        pressedState.set(key, payload.pressed);
        send(type, payload);
    }
}

function poll() {
    const pad = navigator.getGamepads?.().find(Boolean);
    els.gamepadStatus.textContent = pad
        ? `Detectado: ${pad.id}`
        : "Nenhum controle detectado";

    if (pad && ws && ws.readyState === WebSocket.OPEN) {
        const [lx, ly, rx, ry] = pad.axes;
        const mx = axisValue(lx) * MOUSE_SPEED;
        const my = axisValue(ly) * MOUSE_SPEED;
        if (mx !== 0 || my !== 0) {
            send("MOUSE_MOVE", { deltaX: mx, deltaY: my });
        }
        const sx = axisValue(rx) * SCROLL_SPEED;
        const sy = axisValue(ry) * SCROLL_SPEED;
        if (sx !== 0 || sy !== 0) {
            send("SCROLL", { deltaX: sx, deltaY: sy });
        }

        const b = pad.buttons;
        const btn = (i) => b[i]?.pressed || (b[i]?.value ?? 0) > 0.5;

        // Edge-triggered buttons/keys
        sendEdge("mouse:left", "MOUSE_BUTTON", { button: "LEFT", pressed: btn(0) });
        sendEdge("mouse:right", "MOUSE_BUTTON", { button: "RIGHT", pressed: btn(1) });
        sendEdge("key:enter", "KEYBOARD", { key: "ENTER", pressed: btn(2) });
        sendEdge("key:escape", "KEYBOARD", { key: "ESCAPE", pressed: btn(3) });
        sendEdge("key:alttab", "KEYBOARD", { key: "ALT_TAB", pressed: btn(4) });
        sendEdge("key:wintab", "KEYBOARD", { key: "WIN_TAB", pressed: btn(5) });
        // Triggers act as held buttons (index 6=LT right, 7=RT left)
        sendEdge("mouse:right-hold", "MOUSE_BUTTON", { button: "RIGHT", pressed: btn(6) });
        sendEdge("mouse:left-hold", "MOUSE_BUTTON", { button: "LEFT", pressed: btn(7) });
    }

    requestAnimationFrame(poll);
}

// --- Safety: release inputs on hide/close ----------------------------------

document.addEventListener("visibilitychange", () => {
    if (document.visibilityState === "hidden") releaseAll();
});
window.addEventListener("pagehide", releaseAll);
els.btnEnd.addEventListener("click", endSession);

startSession();
requestAnimationFrame(poll);
