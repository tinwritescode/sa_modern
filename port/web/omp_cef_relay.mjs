#!/usr/bin/env node
/**
 * WebSocket <-> omp-cef v1.4.2 (UDP + KCP + libsodium secretbox) bridge for sa_modern Web.
 *
 * Protocol mirrors aurora-mp/omp-cef v1.4.2 (game_port + 2 UDP):
 *   1. Browser opens WS and sends: {"type":"join","playerid":0}
 *   2. Bridge runs raw UDP handshake (RequestJoin -> HandshakeChallenge -> HandshakeFinalize -> JoinResponse)
 *   3. Starts KCP (nodelay=1, interval=10, resend=2, nc=1, wnd=128) carrying crypto_secretbox_easy frames
 *   4. On ServerConfig (4), replies DownloadComplete (7) -> fires OnCefInitialize(playerid, true) on server
 *   5. Forwards EmitEvent (browser commands) and EmitBrowserEvent (page events) as JSON to browser,
 *      and BrowserCreateResult / ClientEmitEvent back to Cef.so.
 *
 * Usage:
 *   NODE_PATH=<path-to-node_modules> node omp_cef_relay.mjs \
 *     --host 127.0.0.1 --port 0 --target-host 127.0.0.1 --target-port 7779
 */
import dgram from "node:dgram";
import { createRequire } from "node:module";

const require = createRequire(import.meta.url);
const { WebSocketServer } = require("ws");
const sodium = require("libsodium-wrappers");
const { Kcp } = require("kcpjs/dist/kcp.js");

const OMP_CEF_VERSION = (1 << 24) | (4 << 16) | (2 << 8) | 0; // 1.4.2.0

const PKT = {
  RequestJoin: 0,
  HandshakeChallenge: 1,
  HandshakeFinalize: 2,
  JoinResponse: 3,
  ServerConfig: 4,
  DownloadComplete: 7,
  EmitEvent: 9,
  EmitBrowserEvent: 10,
  ClientEmitEvent: 11,
};

const enc = new TextEncoder();
const dec = new TextDecoder();

class Writer {
  constructor() { this.bytes = []; }
  u8(v) { this.bytes.push(v & 0xff); return this; }
  u16(v) { return this.u8(v).u8(v >>> 8); }
  u32(v) { return this.u16(v).u16(v >>> 16); }
  raw(arr) { for (const b of arr) this.bytes.push(b); return this; }
  bytesField(arr) { return this.u32(arr.length).raw(arr); }
  string(str) {
    const buf = enc.encode(String(str)).subarray(0, 4096);
    return this.u16(buf.length).raw(buf);
  }
  f32(v) {
    const dv = new DataView(new ArrayBuffer(4));
    dv.setFloat32(0, v, true);
    return this.raw(new Uint8Array(dv.buffer));
  }
  finish() { return Uint8Array.from(this.bytes); }
}

class Reader {
  constructor(bytes) {
    this.bytes = bytes;
    this.view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    this.at = 0;
  }
  get remaining() { return this.bytes.length - this.at; }
  take(n) {
    if (this.at + n > this.bytes.length) throw new Error("truncated packet");
    const pos = this.at;
    this.at += n;
    return pos;
  }
  u8() { return this.view.getUint8(this.take(1)); }
  u16() { return this.view.getUint16(this.take(2), true); }
  u32() { return this.view.getUint32(this.take(4), true); }
  i32() { return this.view.getInt32(this.take(4), true); }
  f32() { return this.view.getFloat32(this.take(4), true); }
  raw(n) { const s = this.take(n); return this.bytes.slice(s, s + n); }
  bytesField(max) {
    const n = this.u32();
    if (n > max) throw new Error("field too long");
    return this.raw(n);
  }
  string() { return dec.decode(this.raw(this.u16())); }
}

function toOmpArg(value) {
  if (typeof value === "string") return { kind: "string", value };
  if (typeof value === "boolean") return { kind: "bool", value };
  if (typeof value === "number") {
    return Number.isInteger(value) ? { kind: "int", value } : { kind: "float", value };
  }
  return { kind: "string", value: String(value ?? "") };
}

function encodeClientEmitEvent(browserId, name, rawArgs) {
  const w = new Writer().u8(PKT.ClientEmitEvent).u32(browserId).string(name).u8(rawArgs.length);
  for (const item of rawArgs) {
    const arg = (item && typeof item === "object" && "kind" in item) ? item : toOmpArg(item);
    if (arg.kind === "string") w.u8(0).string(arg.value);
    else if (arg.kind === "int") w.u8(1).u32(arg.value | 0);
    else if (arg.kind === "float") w.u8(2).f32(arg.value);
    else if (arg.kind === "bool") w.u8(3).u8(arg.value ? 1 : 0);
  }
  return w.finish();
}

function readEvent(r) {
  const browserId = r.i32();
  const name = r.string();
  const count = r.u8();
  const args = [];
  for (let i = 0; i < count; i++) {
    const t = r.u8();
    if (t === 0) args.push(r.string());
    else if (t === 1) args.push(r.i32());
    else if (t === 2) args.push(r.f32());
    else if (t === 3) args.push(r.u8() !== 0);
    else throw new Error(`unknown arg type ${t}`);
  }
  return { browserId, name, args };
}

function decodeServerPacket(bytes) {
  const r = new Reader(bytes);
  const type = r.u8();
  if (type === PKT.HandshakeChallenge) {
    return { kind: "challenge", cookie: r.bytesField(64), serverKey: r.bytesField(32) };
  }
  if (type === PKT.JoinResponse) {
    const accepted = r.u8() !== 0;
    const conv = r.u32();
    r.string(); // resource manifest
    let message = "";
    if (r.remaining > 0) {
      r.u8(); // reject reason
      if (r.remaining >= 4) r.u32(); // serverVersion
      if (r.remaining >= 4) r.u32(); // clientVersion
      if (r.remaining >= 2) message = r.string();
    }
    return { kind: "joinResponse", accepted, conv, message };
  }
  if (type === PKT.ServerConfig) return { kind: "serverConfig" };
  if (type === PKT.EmitEvent) return { kind: "command", ...readEvent(r) };
  if (type === PKT.EmitBrowserEvent) return { kind: "event", ...readEvent(r) };
  return { kind: "other", type };
}

function seal(plain, key) {
  const nonce = sodium.randombytes_buf(sodium.crypto_secretbox_NONCEBYTES);
  const box = sodium.crypto_secretbox_easy(plain, nonce, key);
  const out = new Uint8Array(nonce.length + box.length);
  out.set(nonce, 0);
  out.set(box, nonce.length);
  return out;
}

function openBox(sealed, key) {
  const n = sodium.crypto_secretbox_NONCEBYTES;
  return sodium.crypto_secretbox_open_easy(sealed.subarray(n), sealed.subarray(0, n), key);
}

function startOmpCefSession({ host, port, playerid, onPacket, onReady, onClose }) {
  const sock = dgram.createSocket("udp4");
  let state = { kind: "starting" };
  let retryTimer = null;
  let updateTimer = null;
  const MAX_ATTEMPTS = 8;

  const close = (reason = "closed") => {
    if (state.kind === "closed") return;
    if (state.kind === "connected" && state.kcp) {
      try { state.kcp.release(); } catch {}
    }
    state = { kind: "closed" };
    clearTimeout(retryTimer);
    clearInterval(updateTimer);
    try { sock.close(); } catch {}
    onClose(reason);
  };

  const sendRaw = (bytes) => {
    if (state.kind === "closed") return;
    sock.send(bytes);
  };

  const sendSealed = (bytes) => {
    if (state.kind !== "connected") return;
    state.kcp.send(Buffer.from(seal(bytes, state.tx)));
    state.kcp.flush(false);
  };

  const sendJoin = () => {
    if (state.kind !== "joining") return;
    if (++state.attempts > MAX_ATTEMPTS) return close("join timeout");
    sendRaw(new Writer().u8(PKT.RequestJoin).u32(playerid).u32(OMP_CEF_VERSION).finish());
    retryTimer = setTimeout(sendJoin, 1500);
  };

  const sendFinalize = () => {
    if (state.kind !== "challenged") return;
    if (++state.attempts > MAX_ATTEMPTS) return close("finalize timeout");
    sendRaw(state.finalizePacket);
    retryTimer = setTimeout(sendFinalize, 1500);
  };

  sock.on("message", (data) => {
    if (state.kind === "connected") {
      state.kcp.input(data, true, false);
      for (let sz = state.kcp.peekSize(); sz > 0 && state.kind === "connected"; sz = state.kcp.peekSize()) {
        const msg = Buffer.alloc(sz);
        state.kcp.recv(msg);
        let pkt;
        try {
          pkt = decodeServerPacket(openBox(msg, state.rx));
        } catch (err) {
          console.error("[omp-cef] dropped sealed packet:", err.message);
          continue;
        }
        if (pkt.kind === "serverConfig") {
          sendSealed(new Writer().u8(PKT.DownloadComplete).u32(-1).u32(0).finish());
          onReady();
        } else if (pkt.kind === "command" || pkt.kind === "event") {
          onPacket(pkt);
        }
      }
      return;
    }

    let pkt;
    try { pkt = decodeServerPacket(data); } catch { return; }

    if (pkt.kind === "challenge" && state.kind === "joining") {
      clearTimeout(retryTimer);
      const finalizePacket = new Writer()
        .u8(PKT.HandshakeFinalize)
        .bytesField(pkt.cookie)
        .bytesField(state.keys.publicKey)
        .finish();
      const sessionKeys = sodium.crypto_kx_client_session_keys(
        state.keys.publicKey,
        state.keys.privateKey,
        pkt.serverKey
      );
      state = {
        kind: "challenged",
        attempts: 0,
        finalizePacket,
        rx: sessionKeys.sharedRx,
        tx: sessionKeys.sharedTx,
      };
      sendFinalize();
    } else if (pkt.kind === "joinResponse" && state.kind === "challenged") {
      clearTimeout(retryTimer);
      if (!pkt.accepted) return close(`refused: ${pkt.message}`);
      const kcp = new Kcp(pkt.conv, null);
      kcp.setNoDelay(1, 10, 2, 1);
      kcp.setWndSize(128, 128);
      kcp.setOutput((buf, len) => {
        if (state.kind === "connected") sock.send(Buffer.from(buf.subarray(0, len)));
      });
      state = { kind: "connected", rx: state.rx, tx: state.tx, kcp };
      updateTimer = setInterval(() => {
        if (state.kind === "connected") state.kcp.update();
      }, 10);
      console.error(`[omp-cef] joined playerid=${playerid} conv=${pkt.conv}`);
    }
  });

  sock.on("error", (err) => close(`udp error: ${err.message}`));
  sock.connect(port, host, () => {
    const keys = sodium.crypto_kx_keypair();
    state = { kind: "joining", attempts: 0, keys };
    sendJoin();
  });

  return {
    emit(browserId, name, args) {
      sendSealed(encodeClientEmitEvent(browserId, name, args));
    },
    close: () => close("client closed"),
  };
}

function parseArgs(argv) {
  const out = { host: "127.0.0.1", port: 0, targetHost: "127.0.0.1", targetPort: 7779 };
  for (let i = 2; i < argv.length; i++) {
    const a = argv[i];
    if (a === "--host") out.host = argv[++i];
    else if (a === "--port") out.port = Number(argv[++i]);
    else if (a === "--target-host") out.targetHost = argv[++i];
    else if (a === "--target-port") out.targetPort = Number(argv[++i]);
  }
  return out;
}

await sodium.ready;
const cfg = parseArgs(process.argv);
const wss = new WebSocketServer({ host: cfg.host, port: cfg.port });

wss.on("listening", () => {
  const addr = wss.address();
  console.log(`[omp-cef-relay] ws://${addr.address}:${addr.port} -> udp://${cfg.targetHost}:${cfg.targetPort}`);
});

wss.on("connection", (ws) => {
  let session = null;
  const sendJson = (obj) => {
    if (ws.readyState === ws.OPEN) ws.send(JSON.stringify(obj));
  };

  ws.on("message", (raw) => {
    let msg;
    try { msg = JSON.parse(raw.toString()); } catch { return; }
    if (!msg || typeof msg.type !== "string") return;

    if (msg.type === "join" && Number.isInteger(msg.playerid)) {
      if (session) session.close();
      session = startOmpCefSession({
        host: cfg.targetHost,
        port: cfg.targetPort,
        playerid: msg.playerid,
        onReady: () => sendJson({ type: "ready", playerid: msg.playerid }),
        onPacket: (pkt) => {
          if (pkt.kind === "command") {
            sendJson({ type: "command", name: pkt.name, args: pkt.args });
          } else if (pkt.kind === "event") {
            sendJson({ type: "event", browserId: pkt.browserId, name: pkt.name, args: pkt.args });
          }
        },
        onClose: (reason) => sendJson({ type: "closed", reason }),
      });
    } else if (msg.type === "browser_created" && session) {
      const status = Number(msg.status) || 200;
      const ok = status > 0 && status < 400;
      session.emit(Number(msg.browserId) | 0, "BrowserCreateResult", [
        { kind: "bool", value: ok },
        { kind: "int", value: ok ? 0 : 1 },
        { kind: "string", value: ok ? "Successfully created" : `page status ${status}` },
      ]);
    } else if (msg.type === "emit" && session && typeof msg.name === "string") {
      const args = Array.isArray(msg.args) ? msg.args : [];
      session.emit(Number(msg.browserId) | 0, msg.name, args);
    }
  });

  ws.on("close", () => {
    if (session) {
      session.close();
      session = null;
    }
  });
});
