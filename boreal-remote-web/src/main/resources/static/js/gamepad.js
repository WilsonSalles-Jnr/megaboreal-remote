const BUTTON_LABELS = {
    0: "A", 1: "B", 2: "X", 3: "Y",
    4: "LB", 5: "RB", 6: "LT", 7: "RT",
    8: "View", 9: "Menu", 10: "LS", 11: "RS",
    12: "D-Up", 13: "D-Down", 14: "D-Left", 15: "D-Right",
    16: "Xbox",
};

const els = {
    count: document.getElementById("gamepadCount"),
    infoSection: document.getElementById("gamepadInfoSection"),
    id: document.getElementById("gpId"),
    mapping: document.getElementById("gpMapping"),
    index: document.getElementById("gpIndex"),
    connectedAt: document.getElementById("gpConnectedAt"),
    axesList: document.getElementById("axesList"),
    buttonsGrid: document.getElementById("buttonsGrid"),
    eventLog: document.getElementById("eventLog"),
    visibility: document.getElementById("pageVisibility"),
    focus: document.getElementById("pageFocus"),
    apiSupport: document.getElementById("apiSupport"),
};

const connectedAtByIndex = new Map();

function log(message, kind = "info") {
    const li = document.createElement("li");
    li.dataset.kind = kind;
    li.textContent = `[${new Date().toLocaleTimeString("pt-BR")}] ${message}`;
    els.eventLog.prepend(li);
    while (els.eventLog.children.length > 100) {
        els.eventLog.lastElementChild.remove();
    }
}

function updatePageState() {
    els.visibility.textContent = document.visibilityState;
    els.focus.textContent = document.hasFocus() ? "com foco" : "sem foco";
}

function ensureAxisBars(count) {
    while (els.axesList.children.length < count) {
        const i = els.axesList.children.length;
        const row = document.createElement("div");
        row.className = "diag__axis";
        row.innerHTML = `
            <span>eixo ${i}</span>
            <div class="diag__axis__bar"><div class="diag__axis__fill"></div></div>
            <span class="diag__axis__value">0.000</span>`;
        els.axesList.appendChild(row);
    }
    while (els.axesList.children.length > count) {
        els.axesList.lastElementChild.remove();
    }
}

function ensureButtons(count) {
    while (els.buttonsGrid.children.length < count) {
        const i = els.buttonsGrid.children.length;
        const btn = document.createElement("div");
        btn.className = "diag__button";
        btn.dataset.index = i;
        btn.textContent = BUTTON_LABELS[i] ?? `#${i}`;
        els.buttonsGrid.appendChild(btn);
    }
    while (els.buttonsGrid.children.length > count) {
        els.buttonsGrid.lastElementChild.remove();
    }
}

function poll() {
    const pads = navigator.getGamepads
        ? navigator.getGamepads()
        : [];

    const active = [...(pads ?? [])].filter(Boolean);
    els.count.textContent = active.length === 0
        ? "Nenhum controle detectado."
        : `${active.length} controle(s) detectado(s).`;

    const first = active[0];
    if (!first) {
        els.infoSection.hidden = true;
        ensureAxisBars(0);
        ensureButtons(0);
        requestAnimationFrame(poll);
        return;
    }

    els.infoSection.hidden = false;
    els.id.textContent = first.id;
    els.mapping.textContent = first.mapping || "(sem mapping padrão)";
    els.index.textContent = first.index;
    els.connectedAt.textContent = connectedAtByIndex.get(first.index)
        ?? new Date().toLocaleTimeString("pt-BR");

    const axes = first.axes ?? [];
    ensureAxisBars(axes.length);
    [...els.axesList.children].forEach((row, i) => {
        const value = axes[i] ?? 0;
        row.querySelector(".diag__axis__fill").style.width = `${Math.abs(value) * 50}%`;
        row.querySelector(".diag__axis__fill").style.left = value < 0 ? `${50 + value * 50}%` : "50%";
        row.querySelector(".diag__axis__value").textContent = value.toFixed(3);
    });

    const buttons = first.buttons ?? [];
    ensureButtons(buttons.length);
    [...els.buttonsGrid.children].forEach((el, i) => {
        const pressed = buttons[i]?.pressed ?? false;
        const value = buttons[i]?.value ?? 0;
        el.dataset.pressed = pressed || value > 0.5;
        el.title = `valor: ${value.toFixed(2)}`;
    });

    requestAnimationFrame(poll);
}

// --- Event listeners -------------------------------------------------------

if ("getGamepads" in navigator) {
    els.apiSupport.textContent = "navigator.getGamepads() disponível";
    log("Gamepad API detectada.", "info");
} else {
    els.apiSupport.textContent = "navigator.getGamepads() NÃO disponível";
    log("Gamepad API não está disponível neste navegador.", "error");
}

window.addEventListener("gamepadconnected", (e) => {
    const pad = e.gamepad;
    connectedAtByIndex.set(pad.index, new Date().toLocaleTimeString("pt-BR"));
    log(`Conectado: ${pad.id} (índice ${pad.index}, mapping=${pad.mapping || "none"})`, "info");
});

window.addEventListener("gamepaddisconnected", (e) => {
    const pad = e.gamepad;
    connectedAtByIndex.delete(pad.index);
    log(`Desconectado: ${pad.id} (índice ${pad.index})`, "warn");
});

document.addEventListener("visibilitychange", () => {
    updatePageState();
    log(`Visibilidade alterada: ${document.visibilityState}`, "warn");
});

window.addEventListener("blur", () => {
    updatePageState();
    log("Página perdeu o foco.", "warn");
});

window.addEventListener("focus", () => {
    updatePageState();
    log("Página recuperou o foco.", "info");
});

updatePageState();
requestAnimationFrame(poll);
