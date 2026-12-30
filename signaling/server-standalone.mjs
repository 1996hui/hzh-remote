#!/usr/bin/env node
/**
 * Hzh Remote signaling server — ZERO DEPENDENCY (Node.js >=18 only).
 *
 * Implements RFC 6455 WebSocket on top of node:http(s) so the server needs
 * neither git clone from GitHub nor npm install. Wire protocol is identical to
 * server.mjs: only registration, password challenge, and WebRTC SDP/ICE relay.
 *
 * Environment:
 *   PORT                   listen port (default 8787)
 *   HOST                   bind address (default 0.0.0.0)
 *   WS_PATH                WebSocket path (default /ws)
 *   MAX_CONTROLLERS        max concurrent sessions per host (default 8)
 *   MAX_PENDING_PER_IP     max pending sessions per IP (default 5)
 *   CONNECT_LIMIT_PER_IP   controller_connect attempts per IP per minute (default 30)
 *   TLS_CERT / TLS_KEY     optional PEM paths; when both set the server uses HTTPS/WSS
 */
import http from 'node:http';
import https from 'node:https';
import fs from 'node:fs';
import crypto from 'node:crypto';

const PORT = Number(process.env.PORT || 8787);
const HOST = process.env.HOST || '0.0.0.0';
const WS_PATH = process.env.WS_PATH || '/ws';
const MAX_CONTROLLERS = Number(process.env.MAX_CONTROLLERS || 8);
const MAX_PENDING_PER_IP = Number(process.env.MAX_PENDING_PER_IP || 5);
const CONNECT_LIMIT_PER_IP = Number(process.env.CONNECT_LIMIT_PER_IP || 30);
const TLS_CERT = process.env.TLS_CERT || '';
const TLS_KEY = process.env.TLS_KEY || '';
const MACHINE_ID_RE = /^\d{8}$/;
const MAX_PAYLOAD = 256 * 1024;
const WS_GUID = '258EAFA5-E914-47DA-95CA-C5AB0DC85B11';

/** @type {Map<string, any>} machineId -> host */
const hosts = new Map();
/** @type {Map<string, any>} sessionId -> session */
const sessions = new Map();
/** @type {Map<object, {role: string, machineId?: string, sessionId?: string, alive: boolean, buffer: Buffer, fragments: Buffer[]}>} */
// Map (not WeakMap) so heartbeat / shutdown can iterate live sockets.
const connMeta = new Map();
/** @type {Map<string, {windowStart: number, count: number}>} */
const ipRate = new Map();

const startedAt = Date.now();
const log = (...args) => console.log(new Date().toISOString(), ...args);

function remoteIp(req) {
  const addr = req.socket.remoteAddress || '';
  return addr.startsWith('::ffff:') ? addr.slice(7) : addr;
}

function sendFrame(socket, text) {
  if (socket.destroyed) return;
  const payload = Buffer.from(text, 'utf8');
  const len = payload.length;
  let header;
  if (len < 126) {
    header = Buffer.from([0x81, len]);
  } else if (len < 65536) {
    header = Buffer.alloc(4);
    header[0] = 0x81; header[1] = 126;
    header.writeUInt16BE(len, 2);
  } else {
    header = Buffer.alloc(10);
    header[0] = 0x81; header[1] = 127;
    header.writeBigUInt64BE(BigInt(len), 2);
  }
  try { socket.write(Buffer.concat([header, payload])); } catch { /* ignore */ }
}

function sendJson(meta, obj) {
  if (meta && meta.socket && !meta.socket.destroyed) sendFrame(meta.socket, JSON.stringify(obj));
}

function closeSocket(meta, code = 1000, reason = '') {
  if (!meta || !meta.socket || meta.socket.destroyed) return;
  const payload = Buffer.alloc(2 + Buffer.byteLength(reason, 'utf8'));
  payload.writeUInt16BE(code, 0);
  payload.write(reason, 2, 'utf8');
  try { meta.socket.write(Buffer.concat([Buffer.from([0x88, payload.length]), payload])); } catch { /* ignore */ }
  try { meta.socket.end(); } catch { /* ignore */ }
}

function fail(meta, code, message, extra = {}) {
  sendJson(meta, { type: 'error', code, message, ...extra });
}

function allowConnect(ip) {
  const now = Date.now();
  const rec = ipRate.get(ip);
  if (!rec || now - rec.windowStart >= 60_000) {
    ipRate.set(ip, { windowStart: now, count: 1 });
    return true;
  }
  if (rec.count >= CONNECT_LIMIT_PER_IP) return false;
  rec.count += 1;
  return true;
}

function pendingFromIp(ip) {
  let n = 0;
  for (const s of sessions.values()) {
    if (s.remote === ip && s.state === 'challenging') n += 1;
  }
  return n;
}

function activeCount(host) {
  let n = 0;
  for (const s of host.sessions.values()) if (s.state === 'active') n += 1;
  return n;
}

function removeSession(sessionId, { reason = 'disconnected', notifyHost = false, notifyController = false, closeController = false } = {}) {
  const session = sessions.get(sessionId);
  if (!session) return;
  sessions.delete(sessionId);
  const { host, controllerMeta } = session;
  if (host) host.sessions.delete(sessionId);
  const cmeta = controllerMeta ? connMeta.get(controllerMeta.socket) : null;
  if (cmeta && cmeta.sessionId === sessionId) cmeta.sessionId = undefined;
  if (notifyHost && host) sendJson(host.meta, { type: 'peer_left', sessionId, reason });
  if (notifyController && controllerMeta) {
    sendJson(controllerMeta, { type: 'peer_left', sessionId, reason });
    if (closeController) closeSocket(controllerMeta, 4001, reason);
  }
}

function handleHostRegister(meta, msg) {
  const machineId = String(msg.machineId || '');
  if (!MACHINE_ID_RE.test(machineId)) return fail(meta, 'bad_machine_id', '本机 ID 必须是 8 位数字');
  if (hosts.has(machineId)) return fail(meta, 'machine_taken', '该本机 ID 已在线，请刷新本机 ID 后重试');
  const host = {
    machineId,
    meta,
    name: String(msg.name || 'Host').slice(0, 64),
    version: String(msg.version || '').slice(0, 32),
    authMode: msg.authMode === 'password' ? 'password' : 'key',
    sessions: new Map(),
    connectedAt: Date.now(),
  };
  hosts.set(machineId, host);
  meta.role = 'host';
  meta.machineId = machineId;
  sendJson(meta, { type: 'host_registered', machineId, maxControllers: MAX_CONTROLLERS });
  log(`host online ${machineId} (${host.name}) total=${hosts.size}`);
}

function handleHostUpdate(meta, msg) {
  if (meta.role !== 'host') return fail(meta, 'not_host', '只有被控端可以更新信息');
  const host = hosts.get(meta.machineId);
  if (!host) return fail(meta, 'not_host', '被控端未注册');
  if (msg.name !== undefined) host.name = String(msg.name).slice(0, 64);
  if (msg.authMode === 'key' || msg.authMode === 'password') host.authMode = msg.authMode;
  sendJson(meta, { type: 'host_updated', machineId: host.machineId, authMode: host.authMode });
}

function handleControllerConnect(meta, msg, req) {
  const machineId = String(msg.machineId || '');
  if (!MACHINE_ID_RE.test(machineId)) return fail(meta, 'bad_machine_id', '本机 ID 必须是 8 位数字');
  const ip = remoteIp(req);
  if (!allowConnect(ip)) return fail(meta, 'rate_limited', '请求过于频繁，请稍后再试');
  const host = hosts.get(machineId);
  if (!host) return fail(meta, 'host_offline', '被控端不在线，请检查本机 ID 或稍后重试');
  if (host.sessions.size >= MAX_CONTROLLERS) return fail(meta, 'host_busy', '被控端连接数已满，请稍后再试');
  if (pendingFromIp(ip) >= MAX_PENDING_PER_IP) return fail(meta, 'rate_limited', '待认证请求过多，请稍后再试');

  const sessionId = crypto.randomUUID();
  const session = {
    sessionId,
    machineId,
    host,
    controllerMeta: meta,
    state: 'challenging',
    remote: ip,
    controllerName: String(msg.name || 'Controller').slice(0, 64),
    controllerVersion: String(msg.version || '').slice(0, 32),
    createdAt: Date.now(),
  };
  host.sessions.set(sessionId, session);
  sessions.set(sessionId, session);
  meta.role = 'controller';
  meta.machineId = machineId;
  meta.sessionId = sessionId;
  sendJson(host.meta, {
    type: 'connect_request', sessionId, machineId,
    name: session.controllerName, version: session.controllerVersion, remote: ip,
  });
  sendJson(meta, { type: 'connect_pending', sessionId, machineId });
  log(`session ${sessionId.slice(0, 8)} requested for ${machineId} from ${ip}`);
}

function handleAuthChallenge(meta, msg) {
  if (meta.role !== 'host') return fail(meta, 'not_host', '只有被控端可以发起认证挑战');
  const session = sessions.get(String(msg.sessionId || ''));
  if (!session || session.host.machineId !== meta.machineId) return fail(meta, 'no_session', '会话不存在');
  const authMode = msg.authMode === 'password' ? 'password' : 'key';
  const salt = typeof msg.salt === 'string' ? msg.salt : '';
  const nonce = typeof msg.nonce === 'string' ? msg.nonce : '';
  if (!nonce) return fail(meta, 'bad_challenge', '缺少 nonce');
  if (authMode === 'password' && !salt) return fail(meta, 'bad_challenge', '密码模式缺少 salt');
  session.authMode = authMode;
  session.state = 'challenging';
  sendJson(session.controllerMeta, { type: 'auth_challenge', sessionId: session.sessionId, authMode, salt, nonce });
}

function handleAuthProof(meta, msg) {
  if (meta.role !== 'controller' || !meta.sessionId) return fail(meta, 'not_controller', '只有控制端可以提交认证');
  const session = sessions.get(meta.sessionId);
  if (!session || session.controllerMeta !== meta) return fail(meta, 'no_session', '会话不存在');
  if (typeof msg.proof !== 'string' || !msg.proof) return fail(meta, 'bad_proof', '缺少认证证明');
  sendJson(session.host.meta, { type: 'auth_proof', sessionId: session.sessionId, proof: msg.proof });
}

function handleAuthResult(meta, msg) {
  if (meta.role !== 'host') return fail(meta, 'not_host', '只有被控端可以返回认证结果');
  const session = sessions.get(String(msg.sessionId || ''));
  if (!session || session.host.machineId !== meta.machineId) return fail(meta, 'no_session', '会话不存在');
  const ok = msg.ok === true;
  const message = typeof msg.message === 'string' ? msg.message.slice(0, 200) : '';
  sendJson(session.controllerMeta, { type: 'auth_result', sessionId: session.sessionId, ok, message });
  if (ok) {
    session.state = 'active';
    sendJson(session.host.meta, {
      type: 'controller_joined', sessionId: session.sessionId,
      name: session.controllerName, remote: session.remote, active: activeCount(session.host),
    });
    sendJson(session.controllerMeta, { type: 'connected', sessionId: session.sessionId, machineId: session.machineId });
    log(`session ${session.sessionId.slice(0, 8)} active for ${session.machineId} active=${activeCount(session.host)}`);
  } else {
    log(`session ${session.sessionId.slice(0, 8)} auth failed for ${session.machineId}`);
    removeSession(session.sessionId);
  }
}

function handleSignal(meta, msg) {
  if (!meta.role) return fail(meta, 'not_registered', '连接尚未注册');
  const session = sessions.get(String(msg.sessionId || ''));
  if (!session) return fail(meta, 'no_session', '会话不存在');
  if (session.state !== 'active') return fail(meta, 'not_authenticated', '会话尚未通过认证');
  const data = msg.data;
  if (!data || typeof data !== 'object') return fail(meta, 'bad_signal', '信令内容必须是对象');
  if (meta.role === 'host' && session.host.machineId === meta.machineId) {
    sendJson(session.controllerMeta, { type: 'signal', sessionId: session.sessionId, data });
  } else if (meta.role === 'controller' && session.controllerMeta === meta) {
    sendJson(session.host.meta, { type: 'signal', sessionId: session.sessionId, data });
  } else {
    fail(meta, 'not_participant', '不是该会话的参与者');
  }
}

function handleDisconnect(meta, msg) {
  if (!meta.role) return;
  const sessionId = String(msg.sessionId || meta.sessionId || '');
  const session = sessions.get(sessionId);
  if (!session) return;
  if (meta.role === 'host' && session.host.machineId === meta.machineId) {
    removeSession(sessionId, { reason: 'host_disconnected', notifyController: true });
  } else if (meta.role === 'controller' && session.controllerMeta === meta) {
    removeSession(sessionId, { reason: 'controller_disconnected', notifyHost: true });
  }
}

function handleMessage(meta, req, rawText) {
  let msg;
  try { msg = JSON.parse(rawText); } catch { return fail(meta, 'bad_json', '消息不是合法 JSON'); }
  if (!msg || typeof msg.type !== 'string') return fail(meta, 'bad_message', '缺少 type');
  switch (msg.type) {
    case 'ping': return sendJson(meta, { type: 'pong', t: msg.t });
    case 'host_register': return handleHostRegister(meta, msg);
    case 'host_update': return handleHostUpdate(meta, msg);
    case 'controller_connect': return handleControllerConnect(meta, msg, req);
    case 'auth_challenge': return handleAuthChallenge(meta, msg);
    case 'auth_proof': return handleAuthProof(meta, msg);
    case 'auth_result': return handleAuthResult(meta, msg);
    case 'signal': return handleSignal(meta, msg);
    case 'disconnect': return handleDisconnect(meta, msg);
    default: return fail(meta, 'unknown_type', `未知消息类型: ${msg.type}`);
  }
}

function onUpgrade(req, socket, head) {
  const pathname = new URL(req.url, 'http://localhost').pathname;
  if (pathname !== WS_PATH) {
    socket.write('HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\n');
    socket.destroy();
    return;
  }
  const key = req.headers['sec-websocket-key'];
  if (!key) { socket.destroy(); return; }
  const accept = crypto.createHash('sha1').update(key + WS_GUID).digest('base64');
  socket.write(
    'HTTP/1.1 101 Switching Protocols\r\n' +
    'Upgrade: websocket\r\n' +
    'Connection: Upgrade\r\n' +
    `Sec-WebSocket-Accept: ${accept}\r\n\r\n`
  );
  socket.setNoDelay(true);
  const meta = {
    socket, role: '', machineId: '', sessionId: '', alive: true,
    buffer: Buffer.alloc(0), fragments: [],
  };
  connMeta.set(socket, meta);

  const cleanup = () => {
    if (meta.role === 'host') {
      const host = hosts.get(meta.machineId);
      if (host && host.meta === meta) {
        hosts.delete(meta.machineId);
        for (const sessionId of [...host.sessions.keys()]) {
          const session = sessions.get(sessionId);
          if (session) {
            sendJson(session.controllerMeta, { type: 'peer_left', sessionId, reason: 'host_offline' });
            closeSocket(session.controllerMeta, 4001, 'host_offline');
            sessions.delete(sessionId);
            if (session.controllerMeta) {
              const cm = connMeta.get(session.controllerMeta.socket);
              if (cm) cm.sessionId = undefined;
            }
          }
        }
        host.sessions.clear();
        log(`host offline ${meta.machineId} total=${hosts.size}`);
      }
    } else if (meta.role === 'controller' && meta.sessionId) {
      const session = sessions.get(meta.sessionId);
      if (session && session.controllerMeta === meta) {
        removeSession(meta.sessionId, { reason: 'controller_disconnected', notifyHost: true });
      }
    }
    connMeta.delete(meta.socket);
  };

  socket.on('data', (chunk) => {
    meta.alive = true;
    meta.buffer = Buffer.concat([meta.buffer, chunk]);
    // Parse WebSocket frames (client frames are masked).
    while (meta.buffer.length >= 2) {
      const b0 = meta.buffer[0];
      const b1 = meta.buffer[1];
      const fin = (b0 & 0x80) !== 0;
      const opcode = b0 & 0x0f;
      const masked = (b1 & 0x80) !== 0;
      let len = b1 & 0x7f;
      let offset = 2;
      if (len === 126) {
        if (meta.buffer.length < offset + 2) return;
        len = meta.buffer.readUInt16BE(offset);
        offset += 2;
      } else if (len === 127) {
        if (meta.buffer.length < offset + 8) return;
        const big = meta.buffer.readBigUInt64BE(offset);
        if (big > BigInt(MAX_PAYLOAD)) { socket.destroy(); return; }
        len = Number(big);
        offset += 8;
      }
      if (len > MAX_PAYLOAD) { socket.destroy(); return; }
      const maskLen = masked ? 4 : 0;
      if (meta.buffer.length < offset + maskLen + len) return;
      let payload = meta.buffer.subarray(offset + maskLen, offset + maskLen + len);
      if (masked) {
        const mask = meta.buffer.subarray(offset, offset + 4);
        payload = Buffer.from(payload);
        for (let i = 0; i < payload.length; ++i) payload[i] ^= mask[i & 3];
      }
      meta.buffer = meta.buffer.subarray(offset + maskLen + len);

      if (opcode === 0x8) { closeSocket(meta, 1000); return; }  // close
      if (opcode === 0x9) {                                     // ping -> pong
        try { socket.write(Buffer.concat([Buffer.from([0x8a, payload.length]), payload])); } catch { /* ignore */ }
        continue;
      }
      if (opcode === 0xa) continue;                             // pong
      if (opcode === 0x1 || opcode === 0x0) {                   // text / continuation
        meta.fragments.push(payload);
        if (!fin) continue;
        const full = Buffer.concat(meta.fragments).toString('utf8');
        meta.fragments = [];
        handleMessage(meta, req, full);
      }
    }
  });
  socket.on('end', cleanup);
  socket.on('close', cleanup);
  socket.on('error', cleanup);
}

const requestHandler = (req, res) => {
  if (req.method === 'GET' && req.url === '/health') {
    const body = JSON.stringify({
      ok: true, service: 'hzh-remote-signaling', version: '0.1.0',
      uptimeSec: Math.floor((Date.now() - startedAt) / 1000),
      hosts: hosts.size, sessions: sessions.size,
    });
    res.writeHead(200, { 'Content-Type': 'application/json; charset=utf-8', 'Content-Length': Buffer.byteLength(body) });
    res.end(body);
    return;
  }
  res.writeHead(404, { 'Content-Type': 'application/json; charset=utf-8' });
  res.end(JSON.stringify({ ok: false, error: 'not_found' }));
};

let server;
if (TLS_CERT && TLS_KEY) {
  server = https.createServer({ cert: fs.readFileSync(TLS_CERT), key: fs.readFileSync(TLS_KEY) }, requestHandler);
} else {
  server = http.createServer(requestHandler);
}
server.on('upgrade', onUpgrade);
server.on('error', (error) => { log(`listen failed: ${error.code || error.message}`); process.exit(1); });

const heartbeat = setInterval(() => {
  for (const socket of [...connMeta.keys()]) {
    const meta = connMeta.get(socket);
    if (!meta) continue;
    if (meta.alive === false) { socket.destroy(); continue; }
    meta.alive = false;
    try { socket.write(Buffer.from([0x89, 0])); } catch { /* ignore */ }
  }
}, 30_000);

server.listen(PORT, HOST, () => {
  const proto = TLS_CERT && TLS_KEY ? 'wss' : 'ws';
  log(`hzh-remote signaling (standalone) listening on ${proto}://${HOST}:${PORT}${WS_PATH}`);
});

function shutdown() {
  clearInterval(heartbeat);
  for (const socket of connMeta.keys()) closeSocket(connMeta.get(socket), 1001, 'server_shutdown');
  server.close(() => process.exit(0));
  setTimeout(() => process.exit(0), 1000).unref();
}
process.on('SIGINT', shutdown);
process.on('SIGTERM', shutdown);
