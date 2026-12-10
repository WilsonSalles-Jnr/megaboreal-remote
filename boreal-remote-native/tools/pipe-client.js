// Minimal client for boreal-media-engine's two unidirectional pipes.
// Usage: node pipe-client.js <baseName> [secs]
const net = require('net');
const base = process.argv[2] || 'boreal-test';
const secs = parseInt(process.argv[3] || '5', 10);

const cmd = net.connect(`\\\\.\\pipe\\${base}-cmd`);
const evt = net.connect(`\\\\.\\pipe\\${base}-evt`);
let buf = '';
let mjpegCount = 0;
let cmdReady = false, evtReady = false;

function send(type, payload, id) {
    cmd.write(JSON.stringify({protocolVersion: 1, type, requestId: id, payload}) + '\n');
}
function maybeStart() {
    if (cmdReady && evtReady) {
        send('START_STREAM', {width: 0, height: 0, fps: 30, videoCodec: 'H264', videoBitrate: 6000000, audioEnabled: false}, 'r1');
    }
}

evt.on('data', d => {
    buf += d.toString('utf8');
    let idx;
    while ((idx = buf.indexOf('\n')) >= 0) {
        const line = buf.slice(0, idx); buf = buf.slice(idx + 1);
        if (!line.trim()) continue;
        if (line.startsWith('MJPEG ')) { mjpegCount++; continue; }
        try {
            const m = JSON.parse(line);
            console.log('EVT', m.type || '?', JSON.stringify(m).slice(0, 220));
        } catch { console.log('EVT raw:', line.slice(0, 120)); }
    }
});
cmd.on('connect', () => { cmdReady = true; console.log('cmd connected'); maybeStart(); });
evt.on('connect', () => { evtReady = true; console.log('evt connected'); maybeStart(); });
setTimeout(() => send('GET_STATUS', {}, 'r2'), 3000);
setTimeout(() => send('SHUTDOWN', {}, 'r3'), secs * 1000);
setTimeout(() => { console.log('mjpeg frames received:', mjpegCount); process.exit(0); }, secs * 1000 + 800);
