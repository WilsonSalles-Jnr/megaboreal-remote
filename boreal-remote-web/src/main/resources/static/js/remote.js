const DEADZONE = 0.18;
const MOUSE_SPEED = 22;   // pixels per frame at full deflection
const SCROLL_SPEED = 6;   // scroll units per frame
const PROTOCOL_VERSION = 1;
const desktopInput = new URLSearchParams(location.search).get("mode") === "desktop";

const els = {
    connStatus: document.getElementById("connStatus"),
    screenMessage: document.getElementById("screenMessage"),
    remoteVideo: document.getElementById("remoteVideo"),
    remoteAudio: document.getElementById("remoteAudio"),
    mjpegCanvas: document.getElementById("mjpegCanvas"),
    gamepadStatus: document.getElementById("gamepadStatus"),
    sessionInfo: document.getElementById("sessionInfo"),
    btnEnd: document.getElementById("btnEnd"),
    btnFullscreen: document.getElementById("btnFullscreen"),
    screen: document.getElementById("screen"),
    appList: document.getElementById("appList"),
    lastEvent: document.getElementById("lastEvent"),
    latencyValue: document.getElementById("latencyValue"),
    latencyDetail: document.getElementById("latencyDetail"),
    resList: document.getElementById("resList"),
    resStatus: document.getElementById("resStatus"),
    audioList: document.getElementById("audioList"),
};

let ws = null;
let sessionId = null;
let sessionActive = false;
let pc = null; // RTCPeerConnection
let gamepadTxCount = 0;
let webrtcRestartTimer = null;
let webrtcRestartAttempts = 0;
const pressedState = new Map(); // "type:detail" -> true

function setStatus(text, tone) {
    els.connStatus.textContent = text;
    els.connStatus.className = `remote__status remote__status--${tone}`;
}

function send(type, payload, quiet = false) {
    if (!ws || ws.readyState !== WebSocket.OPEN) return;
    ws.send(JSON.stringify({
        version: PROTOCOL_VERSION,
        type,
        sessionId,
        payload,
    }));
    if (!quiet) {
        els.lastEvent.textContent = `${type} · ${new Date().toLocaleTimeString("pt-BR")}`;
    }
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
        if (!res.ok) {
            let detail = `HTTP ${res.status}`;
            try {
                const body = await res.text();
                if (body) detail += ` — ${body.slice(0, 160)}`;
            } catch { /* ignore */ }
            throw new Error(detail);
        }
        const data = await res.json();
        sessionId = data.sessionId;
        els.sessionInfo.textContent = sessionId.slice(0, 8) + "…";
        sessionActive = true;
        connectWs();
        loadApplications();
        renderResolutions();
        renderAudioToggle();
    } catch (err) {
        console.error("session start failed", err);
        setStatus("Erro", "err");
        els.screenMessage.textContent =
            `Não foi possível iniciar a sessão: ${err?.message ?? "erro desconhecido"}`;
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

// Browsers (especially Xbox Edge) may block unmuted audio autoplay. Retry
// play() on real user gestures and surface the failure instead of staying
// silent forever.
function tryPlayAudio() {
    if (!els.remoteAudio || !els.remoteAudio.srcObject) return;
    if (!els.remoteAudio.paused) return;
    els.remoteAudio.play().then(() => {
        els.lastEvent.textContent = "Áudio ativado";
    }).catch((err) => {
        els.lastEvent.textContent = `Áudio bloqueado: ${err?.message ?? err}`;
    });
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
                els.remoteAudio.volume = 1.0;
                tryPlayAudio();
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
            const state = pc.connectionState;
            els.lastEvent.textContent = `WebRTC: ${state}`;
            if (state === "connected") {
                webrtcRestartAttempts = 0;
                els.screenMessage.textContent = "";
            } else if ((state === "failed" || state === "disconnected") && sessionActive) {
                scheduleWebRtcRestart();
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
            els.lastEvent.textContent = "Engine WebRTC falhou — reconectando…";
            scheduleWebRtcRestart();
        }
    } catch (err) {
        els.lastEvent.textContent = `Sinalização: ${err.message}`;
    }
}

function scheduleWebRtcRestart() {
    if (webrtcRestartTimer) return;
    webrtcRestartAttempts++;
    const delay = Math.min(8000, 1500 * webrtcRestartAttempts);
    els.lastEvent.textContent = `WebRTC caiu — reconectando em ${Math.round(delay / 1000)}s…`;
    webrtcRestartTimer = setTimeout(() => {
        webrtcRestartTimer = null;
        // A transient "disconnected" may have recovered on its own.
        if (pc && pc.connectionState === "connected") return;
        teardownWebRtc();
        startWebRtc();
    }, delay);
}

function teardownWebRtc() {
    if (webrtcRestartTimer) {
        clearTimeout(webrtcRestartTimer);
        webrtcRestartTimer = null;
    }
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

// --- Streaming quality (resolution presets) --------------------------------

const RESOLUTIONS = [
    { label: "360p", width: 640, height: 360, videoBitrate: 800_000 },
    { label: "480p", width: 854, height: 480, videoBitrate: 1_500_000 },
    { label: "720p", width: 1280, height: 720, videoBitrate: 2_500_000 },
    { label: "1080p", width: 1920, height: 1080, videoBitrate: 4_000_000 },
];

function renderResolutions() {
    els.resList.innerHTML = "";
    for (const res of RESOLUTIONS) {
        const li = document.createElement("li");
        const btn = document.createElement("button");
        btn.textContent = res.label;
        btn.addEventListener("click", () => {
            send("SET_RESOLUTION", {
                width: res.width,
                height: res.height,
                videoBitrate: res.videoBitrate,
            });
            els.resList.querySelectorAll("button").forEach((b) =>
                b.classList.toggle("active", b === btn));
            els.resStatus.textContent = `Aplicando ${res.label}…`;
        });
        li.appendChild(btn);
        els.resList.appendChild(li);
    }
}

// --- Audio toggle ----------------------------------------------------------

function renderAudioToggle() {
    els.audioList.innerHTML = "";
    for (const [label, enabled] of [["Ligado", true], ["Desligado", false]]) {
        const li = document.createElement("li");
        const btn = document.createElement("button");
        btn.textContent = label;
        btn.classList.toggle("active", enabled);
        btn.addEventListener("click", () => {
            send("SET_AUDIO_ENABLED", { enabled });
            els.audioList.querySelectorAll("button").forEach((b) =>
                b.classList.toggle("active", b === btn));
            els.lastEvent.textContent = `Áudio ${label.toLowerCase()}`;
        });
        li.appendChild(btn);
        els.audioList.appendChild(li);
    }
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

// Periodic WebRTC stats: shows inbound audio/video packet counters so we can
// tell "no RTP arriving" apart from "RTP arriving but not playing".
setInterval(async () => {
    if (!pc || pc.connectionState !== "connected") return;
    try {
        const stats = await pc.getStats();
        let audio = null;
        let video = null;
        stats.forEach((r) => {
            if (r.type !== "inbound-rtp") return;
            if (r.kind === "audio") audio = r;
            else if (r.kind === "video") video = r;
        });
        const parts = [];
        if (audio) {
            const kb = audio.kind === "audio" && audio.bytesReceived
                ? ` ${(audio.bytesReceived / 1024).toFixed(0)}KB` : "";
            parts.push(`A pkts=${audio.packetsReceived ?? 0} lvl=${(audio.audioLevel ?? 0).toFixed(3)}${kb}`);
        } else {
            parts.push("A nenhum");
        }
        if (video) {
            parts.push(`V pkts=${video.packetsReceived ?? 0} fps=${(video.framesPerSecond ?? 0).toFixed(0)}`);
        }
        els.lastEvent.textContent = `WebRTC ${parts.join(" · ")}`;
    } catch { /* stats unavailable */ }
}, 3000);

// Latency readout, refreshed every second while the peer is connected.
// "Latência" = RTT/2 + jitter buffer médio da janela recente (delta de 1s —
// a média acumulada do getStats esconderia regressões recentes).
let prevVideoStats = null;
setInterval(async () => {
    if (!pc || pc.connectionState !== "connected") {
        els.latencyValue.textContent = "—";
        els.latencyDetail.textContent = "Sem conexão";
        prevVideoStats = null;
        return;
    }
    try {
        const stats = await pc.getStats();
        let rtt = null;
        let availBitrate = null;
        let video = null;
        let remoteVideo = null;
        stats.forEach((r) => {
            if (r.type === "candidate-pair" &&
                (r.nominated === true || r.state === "succeeded")) {
                if (typeof r.currentRoundTripTime === "number" &&
                    (rtt === null || r.currentRoundTripTime < rtt)) {
                    rtt = r.currentRoundTripTime;
                }
                if (typeof r.availableOutgoingBitrate === "number" &&
                    (availBitrate === null || r.availableOutgoingBitrate > availBitrate)) {
                    availBitrate = r.availableOutgoingBitrate;
                }
            }
            if (r.type === "inbound-rtp" && r.kind === "video") {
                // Com RTX há um inbound-rtp extra para o stream de
                // retransmissão (fica ~0 bytes sem perda). Fica o de maior
                // bytesReceived, que é o stream de mídia.
                if (video === null ||
                    (r.bytesReceived ?? 0) > (video.bytesReceived ?? 0)) {
                    video = r;
                }
            }
            // Receiver-side view: RTT e perda medidos do nosso lado.
            // Não tem `kind` (um por m-line) — fica o de maior fractionLost,
            // que na prática é o de vídeo quando há perda.
            if (r.type === "remote-inbound-rtp" &&
                (remoteVideo === null ||
                 (r.fractionLost ?? 0) > (remoteVideo.fractionLost ?? 0))) {
                remoteVideo = r;
            }
        });
        // RTT medido pelo receptor é mais representativo que o candidate-pair.
        if (remoteVideo && typeof remoteVideo.roundTripTime === "number") {
            rtt = remoteVideo.roundTripTime;
        }

        const jbAvg = video && video.jitterBufferEmittedCount > 0
            ? video.jitterBufferDelay / video.jitterBufferEmittedCount
            : null;
        let jbRecent = null;
        if (video && prevVideoStats &&
            typeof video.jitterBufferDelay === "number" &&
            typeof prevVideoStats.jitterBufferDelay === "number") {
            const dDelay = video.jitterBufferDelay - prevVideoStats.jitterBufferDelay;
            const dEmitted = (video.jitterBufferEmittedCount ?? 0) -
                (prevVideoStats.jitterBufferEmittedCount ?? 0);
            if (dEmitted > 0 && dDelay >= 0) {
                jbRecent = dDelay / dEmitted;
            }
        }
        // Bitrate real de vídeo recebido: delta de bytesReceived na janela
        // de 1s. Diferente do candidate-pair.availableOutgoingBitrate, que
        // estima a banda de UPLINK do cliente (irrelevante num viewer).
        let rxBitrate = null;
        if (video && prevVideoStats &&
            typeof video.bytesReceived === "number" &&
            typeof video.timestamp === "number" &&
            typeof prevVideoStats.bytesReceived === "number" &&
            typeof prevVideoStats.timestamp === "number") {
            const dBytes = (video.bytesReceived + (video.headerBytesReceived ?? 0)) -
                (prevVideoStats.bytesReceived + (prevVideoStats.headerBytesReceived ?? 0));
            const dT = video.timestamp - prevVideoStats.timestamp;
            if (dT > 0 && dBytes >= 0) {
                rxBitrate = (dBytes * 8) / dT;
            }
        }
        // Perda de pacotes medida no receptor: remote-inbound-rtp só existe
        // no lado que envia, então no cliente usamos packetsLost/
        // packetsReceived do inbound-rtp de vídeo (delta na janela de 1s).
        let loss = null;
        if (video && typeof video.packetsReceived === "number" &&
            typeof video.packetsLost === "number") {
            const cumLost = Math.max(0, video.packetsLost);
            const cumTotal = video.packetsReceived + cumLost;
            if (prevVideoStats &&
                typeof prevVideoStats.packetsReceived === "number" &&
                typeof prevVideoStats.packetsLost === "number") {
                const dRecv = video.packetsReceived - prevVideoStats.packetsReceived;
                const dLost = Math.max(0, video.packetsLost) -
                    Math.max(0, prevVideoStats.packetsLost);
                const dTotal = dRecv + dLost;
                if (dTotal > 0) {
                    loss = Math.max(0, dLost) / dTotal;
                }
            }
            if (loss === null && cumTotal > 0) {
                loss = cumLost / cumTotal;
            }
        }
        if (video) {
            prevVideoStats = {
                jitterBufferDelay: video.jitterBufferDelay,
                jitterBufferEmittedCount: video.jitterBufferEmittedCount,
                bytesReceived: video.bytesReceived,
                headerBytesReceived: video.headerBytesReceived,
                timestamp: video.timestamp,
                packetsReceived: video.packetsReceived,
                packetsLost: video.packetsLost,
            };
        } else {
            prevVideoStats = null;
        }
        const jb = jbRecent ?? jbAvg;

        const parts = [];
        if (rtt !== null) parts.push(`RTT ${(rtt * 1000).toFixed(0)}ms`);
        if (jb !== null) parts.push(`jb ${(jb * 1000).toFixed(1)}ms`);
        if (loss !== null) parts.push(`loss ${(loss * 100).toFixed(1)}%`);
        if (rxBitrate !== null) parts.push(`rx ${(rxBitrate / 1e6).toFixed(1)}Mb`);
        if (availBitrate !== null) parts.push(`bw ${(availBitrate / 1e6).toFixed(1)}Mb`);
        els.latencyDetail.textContent = parts.length ? parts.join(" · ") : "Coletando…";

        if (rtt !== null && jb !== null) {
            const totalMs = (rtt / 2 + jb) * 1000;
            els.latencyValue.textContent = `${totalMs.toFixed(0)} ms`;
            els.latencyValue.style.color = totalMs < 50 ? "var(--ok)" :
                totalMs < 150 ? "var(--warn)" : "var(--error)";
        } else {
            els.latencyValue.textContent = "—";
        }
    } catch { /* stats unavailable */ }
}, 1000);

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

function clamp01(value) {
    return Math.max(0, Math.min(1, Number.isFinite(value) ? value : 0));
}

function gamepadPayload(pad) {
    return {
        gamepadIndex: pad.index,
        axes: Array.from(pad.axes ?? []).map((value) =>
            Math.max(-1, Math.min(1, Number.isFinite(value) ? value : 0))),
        buttons: Array.from(pad.buttons ?? []).map((button) =>
            clamp01(button?.value ?? (button?.pressed ? 1 : 0))),
        sampledAtMillis: Date.now(),
    };
}

function sendGamepadState(pad) {
    send("GAMEPAD_STATE", gamepadPayload(pad), true);
}

function poll() {
    const api = typeof navigator.getGamepads;
    const pads = api === "function" ? navigator.getGamepads() : [];
    const pad = pads ? Array.from(pads).find(Boolean) : null;
    let statusText;
    if (api !== "function") {
        statusText = "Gamepad API indisponível neste navegador";
    } else {
        statusText = pad
            ? `Detectado: ${pad.id}`
            : `Nenhum controle detectado (pads=${pads ? pads.length : "?"})`;
    }

    if (pad && ws && ws.readyState === WebSocket.OPEN) {
        sendGamepadState(pad);
        gamepadTxCount++;
        if (gamepadTxCount % 30 === 0) {
            statusText += ` · TX ${gamepadTxCount}`;
        }
        // A gamepad button press may count as user activation for autoplay.
        if (pad.buttons.some((b) => b?.pressed)) {
            tryPlayAudio();
        }
    }
    els.gamepadStatus.textContent = statusText;

    if (desktopInput && pad && ws && ws.readyState === WebSocket.OPEN) {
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
// Any click/keypress is a user gesture that unlocks audio playback.
document.addEventListener("click", tryPlayAudio);
document.addEventListener("keydown", tryPlayAudio);
window.addEventListener("pagehide", releaseAll);
els.btnEnd.addEventListener("click", endSession);

// Fullscreen toggles the screen section so the remote desktop fills the
// display; falls back to the whole document if section fullscreen is denied.
if (els.btnFullscreen) {
    els.btnFullscreen.addEventListener("click", async () => {
        try {
            if (document.fullscreenElement) {
                await document.exitFullscreen();
            } else if (els.screen && els.screen.requestFullscreen) {
                await els.screen.requestFullscreen();
            } else if (document.documentElement.requestFullscreen) {
                await document.documentElement.requestFullscreen();
            }
        } catch { /* fullscreen denied — e.g. iframe policy on the client */ }
    });
    document.addEventListener("fullscreenchange", () => {
        els.btnFullscreen.textContent = document.fullscreenElement
            ? "Sair da tela cheia"
            : "Tela cheia";
    });
}

startSession();
requestAnimationFrame(poll);
