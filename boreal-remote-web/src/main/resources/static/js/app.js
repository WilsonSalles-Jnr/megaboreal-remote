const STATUS_URL = "/api/v1/system/status";
const POLL_INTERVAL_MS = 3000;

const els = {
    hostStatus: document.getElementById("hostStatus"),
    sessionStatus: document.getElementById("sessionStatus"),
    videoStatus: document.getElementById("videoStatus"),
    audioStatus: document.getElementById("audioStatus"),
    streamingStatus: document.getElementById("streamingStatus"),
    message: document.getElementById("message"),
    lastUpdate: document.getElementById("lastUpdate"),
};

function toneFor(value, truthyLabels) {
    if (value == null) return null;
    const v = String(value).toUpperCase();
    if (truthyLabels.includes(v)) return "ok";
    if (["FAILED", "ERROR", "STOPPED", "REVOKED"].includes(v)) return "error";
    if (["CONNECTING", "RECONNECTING", "STARTING", "DEGRADED"].includes(v)) return "warn";
    return null;
}

function setValue(el, value, tone) {
    el.textContent = value ?? "—";
    if (tone) {
        el.dataset.tone = tone;
    } else {
        delete el.dataset.tone;
    }
}

async function refresh() {
    try {
        const res = await fetch(STATUS_URL, { cache: "no-store" });
        if (!res.ok) throw new Error(`HTTP ${res.status}`);
        const data = await res.json();

        setValue(els.hostStatus, data.hostStatus, toneFor(data.hostStatus, ["READY"]));
        setValue(els.sessionStatus, data.sessionStatus ?? "Nenhuma", toneFor(data.sessionStatus, ["STREAMING", "ACTIVE"]));
        setValue(els.videoStatus, data.video ? "Ativo" : "Inativo", data.video ? "ok" : null);
        setValue(els.audioStatus, data.audio ? "Ativo" : "Inativo", data.audio ? "ok" : null);
        setValue(
            els.streamingStatus,
            data.streamingResolution ? `${data.streamingResolution} @ ${data.streamingFps}fps` : null,
            toneFor(data.mediaStatus, ["RUNNING"])
        );

        els.message.textContent = data.lastError
            ? `Último erro: ${data.lastError}`
            : "";
        els.lastUpdate.textContent = `Atualizado às ${new Date().toLocaleTimeString("pt-BR")}`;
    } catch (err) {
        els.message.textContent = "Host inacessível. Verifique se o Boreal Remote está em execução.";
        els.lastUpdate.textContent = "Falha ao consultar status";
    }
}

refresh();
setInterval(refresh, POLL_INTERVAL_MS);
