#pragma once
#include <emscripten.h>

// Preserve the native length-prefixed byte stream across WebSocket frames.
EM_JS(void, browserConnect, (), {
    const ws = new WebSocket('ws://' + location.host + '/game');
    Module.qbSocket = ws;
    ws.binaryType = 'arraybuffer';
    ws.inbox = [];
    ws.bytes = 0;
    ws.onmessage = e => {
        ws.bytes += e.data.byteLength;
        if (ws.bytes > 1048576) { ws.close(); return; }
        ws.inbox.push(new Uint8Array(e.data));
    };
});
EM_JS(void, browserClose, (), {
    if (Module.qbSocket) Module.qbSocket.close();
    Module.qbSocket = null;
});
EM_JS(int, browserSend, (const void* data, int length), {
    const ws = Module.qbSocket;
    if (!ws || ws.readyState >= 2) return -1;
    if (!ws.readyState || ws.bufferedAmount > 65536) return 0;
    ws.send(HEAPU8.subarray(data,data+length));
    return length;
});
EM_JS(int, browserRead, (void* data, int length), {
    const ws = Module.qbSocket;
    if (!ws) return -1;
    if (!ws.inbox.length) return ws.readyState >= 2 ? -1 : 0;
    const frame = ws.inbox[0];
    const n = Math.min(length,frame.byteLength);
    HEAPU8.set(frame.subarray(0,n),data);
    if (n === frame.byteLength) ws.inbox.shift();
    else ws.inbox[0] = frame.subarray(n);
    ws.bytes -= n;
    return n;
});
