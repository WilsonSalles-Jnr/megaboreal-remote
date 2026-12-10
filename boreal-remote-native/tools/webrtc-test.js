// Tests the real WebRTC path: connects pipes, sends a recvonly SDP offer via
// SIGNAL, expects an ANSWER (+ICE) back as WEBRTC_EVENT.
// Usage: node webrtc-test.js [baseName] [secs]
const net = require('net');
const base = process.argv[2] || 'boreal-test';
const secs = parseInt(process.argv[3] || '15', 10);

const cmd = net.connect(`\\\\.\\pipe\\${base}-cmd`);
const evt = net.connect(`\\\\.\\pipe\\${base}-evt`);
let buf = '';
let cmdReady = false, evtReady = false;

const fp = Array.from({length: 32}, (_, i) =>
    (i * 37 % 256).toString(16).padStart(2, '0')).join(':');

const offer = [
    'v=0',
    'o=- 4611733050430661711 2 IN IP4 127.0.0.1',
    's=-',
    't=0 0',
    'a=group:BUNDLE 0 1',
    'a=msid-semantic: WMS',
    'm=video 9 UDP/TLS/RTP/SAVPF 96',
    'c=IN IP4 0.0.0.0',
    'a=rtcp:9 IN IP4 0.0.0.0',
    'a=ice-ufrag:ufragtest',
    'a=ice-pwd:passwordpasswordpassword',
    'a=fingerprint:sha-256 ' + fp,
    'a=setup:actpass',
    'a=mid:0',
    'a=recvonly',
    'a=rtcp-mux',
    'a=rtpmap:96 VP8/90000',
    'a=rtcp-fb:96 nack',
    'a=rtcp-fb:96 nack pli',
    'm=audio 9 UDP/TLS/RTP/SAVPF 111',
    'c=IN IP4 0.0.0.0',
    'a=rtcp:9 IN IP4 0.0.0.0',
    'a=ice-ufrag:ufragtest',
    'a=ice-pwd:passwordpasswordpassword',
    'a=fingerprint:sha-256 ' + fp,
    'a=setup:actpass',
    'a=mid:1',
    'a=recvonly',
    'a=rtcp-mux',
    'a=rtpmap:111 opus/48000/2',
    'a=fmtp:111 minptime=10;useinbandfec=1',
    ''
].join('\r\n');

function send(type, payload, id) {
    cmd.write(JSON.stringify({protocolVersion: 1, type, requestId: id, payload}) + '\n');
}
function maybeStart() {
    if (cmdReady && evtReady) {
        send('START_STREAM', {width: 0, height: 0, fps: 30, videoCodec: 'H264', videoBitrate: 6000000, audioEnabled: false}, 'r1');
        setTimeout(() => {
            send('SIGNAL', {kind: 'OFFER', sdp: offer}, 'sig1');
            console.log('offer sent');
        }, 500);
    }
}

evt.on('data', d => {
    buf += d.toString('utf8');
    let idx;
    while ((idx = buf.indexOf('\n')) >= 0) {
        const line = buf.slice(0, idx); buf = buf.slice(idx + 1);
        if (!line.trim()) continue;
        if (line.startsWith('MJPEG ')) continue;
        try {
            const m = JSON.parse(line);
            const p = m.payload || {};
            if (m.type === 'WEBRTC_EVENT') {
                console.log('WEBRTC_EVENT kind=' + p.kind,
                    'sdpLen=' + (p.sdp || '').length);
                if (p.candidate) console.log('  CAND:', p.candidate);
                if (p.sdp) console.log('--- SDP ---\n' + p.sdp.slice(0, 1500));
            } else {
                console.log('EVT', m.type || '?', JSON.stringify(m).slice(0, 200));
            }
        } catch { console.log('EVT raw:', line.slice(0, 120)); }
    }
});
cmd.on('connect', () => { cmdReady = true; console.log('cmd connected'); maybeStart(); });
evt.on('connect', () => { evtReady = true; console.log('evt connected'); maybeStart(); });
setTimeout(() => send('SHUTDOWN', {}, 'r3'), secs * 1000);
setTimeout(() => process.exit(0), secs * 1000 + 800);
