#!/usr/bin/env node
/**
 * Hzh Remote signaling server.
 *
 * Only relays registration, password challenge, and WebRTC SDP/ICE messages.
 * It never sees the controller password or the derived key:
 *   host -> auth_challenge {authMode, salt, nonce}
 *   controller -> auth_proof {HMAC(derivedKey, nonce)}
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
import { WebSocketServer } from 'ws';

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

/** @type {Map<string, any>} machineId -> host */
const hosts = new Map();
/** @type {Map<string, any>} sessionId -> session */
const sessions = new Map();
/** @type {WeakMap<any, {role: string, machineId?: string, sessionId?: string}>} */
const wsMeta = new WeakMap();
/** @type {Map<string, {windowStart: number, count: number}>} */
const ipRate = new Map();

const startedAt = Date.now();

function log(...args) {
  console.log(new Date().toISOString(), ...args);
}

function remoteIp(req) {
  const addr = req.socket.remoteAddress || '';
  return addr.startsWith('::ffff:') ? addr.slice(7) : addr;
}

function send(ws, obj) {
  if (ws && ws.readyState === 1) {
    ws.send(JSON.stringify(obj));
  }
}

function fail(ws, code, message, extra = {}) {
  send(ws, { type: 'error', code, message, ...extra });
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
  const { host, controllerWs } = session;
  if (host) host.sessions.delete(sessionId);
  const meta = controllerWs ? wsMeta.get(controllerWs) : null;
  if (meta && meta.sessionId === sessionId) meta.sessionId = undefined;
  if (notifyHost && host) send(host.ws, { type: 'peer_left', sessionId, reason });
  if (notifyController && controllerWs) {
    send(controllerWs, { type: 'peer_left', sessionId, reason });
    if (closeController) {
      try { controllerWs.close(4001, reason); } catch { /* ignore */ }
    }
  }
}

function handleHostRegister(ws, msg) {
  const machineId = String(msg.machineId || '');
  if (!MACHINE_ID_RE.test(machineId)) return fail(ws, 'bad_machine_id', '本机 ID 必须是 8 位数字');
  if (hosts.has(machineId)) return fail(ws, 'machine_taken', '该本机 ID 已在线，请刷新本机 ID 后重试');
  const host = {
    machineId,
    ws,
    name: String(msg.name || 'Host').slice(0, 64),
    version: String(msg.version || '').slice(0, 32),
    authMode: msg.authMode === 'password' ? 'password' : 'key',
    sessions: new Map(),
    connectedAt: Date.now(),
  };
  hosts.set(machineId, host);
  wsMeta.set(ws, { role: 'host', machineId });
  send(ws, { type: 'host_registered', machineId, maxControllers: MAX_CONTROLLERS });
  log(`host online ${machineId} (${host.name}) total=${hosts.size}`);
}

function handleHostUpdate(ws, msg) {
  const meta = wsMeta.get(ws);
  if (!meta || meta.role !== 'host') return fail(ws, 'not_host', '只有被控端可以更新信息');
  const host = hosts.get(meta.machineId);
  if (!host) return fail(ws, 'not_host', '被控端未注册');
  if (msg.name !== undefined) host.name = String(msg.name).slice(0, 64);
  if (msg.authMode === 'key' || msg.authMode === 'password') host.authMode = msg.authMode;
  send(ws, { type: 'host_updated', machineId: host.machineId, authMode: host.authMode });
}

function handleControllerConnect(ws, msg, req) {
  const machineId = String(msg.machineId || '');
  if (!MACHINE_ID_RE.test(machineId)) return fail(ws, 'bad_machine_id', '本机 ID 必须是 8 位数字');
  const ip = remoteIp(req);
  if (!allowConnect(ip)) return fail(ws, 'rate_limited', '请求过于频繁，请稍后再试');
  const host = hosts.get(machineId);
  if (!host) return fail(ws, 'host_offline', '被控端不在线，请检查本机 ID 或稍后重试');
  if (host.sessions.size >= MAX_CONTROLLERS) return fail(ws, 'host_busy', '被控端连接数已满，请稍后再试');
  if (pendingFromIp(ip) >= MAX_PENDING_PER_IP) return fail(ws, 'rate_limited', '待认证请求过多，请稍后再试');

  const sessionId = crypto.randomUUID();
  const session = {
    sessionId,
    machineId,
    host,
    controllerWs: ws,
    state: 'challenging',
    remote: ip,
    controllerName: String(msg.name || 'Controller').slice(0, 64),
    controllerVersion: String(msg.version || '').slice(0, 32),
    createdAt: Date.now(),
  };
  host.sessions.set(sessionId, session);
  sessions.set(sessionId, session);
  wsMeta.set(ws, { role: 'controller', machineId, sessionId });
  send(host.ws, {
    type: 'connect_request',
    sessionId,
    machineId,
    name: session.controllerName,
    version: session.controllerVersion,
    remote: ip,
  });
  send(ws, { type: 'connect_pending', sessionId, machineId });
  log(`session ${sessionId.slice(0, 8)} requested for ${machineId} from ${ip}`);
}

function handleAuthChallenge(ws, msg) {
  const meta = wsMeta.get(ws);
  if (!meta || meta.role !== 'host') return fail(ws, 'not_host', '只有被控端可以发起认证挑战');
  const session = sessions.get(String(msg.sessionId || ''));
  if (!session || session.host.machineId !== meta.machineId) return fail(ws, 'no_session', '会话不存在');
  const authMode = msg.authMode === 'password' ? 'password' : 'key';
  const salt = typeof msg.salt === 'string' ? msg.salt : '';
  const nonce = typeof msg.nonce === 'string' ? msg.nonce : '';
  if (!nonce) return fail(ws, 'bad_challenge', '缺少 nonce');
  if (authMode === 'password' && !salt) return fail(ws, 'bad_challenge', '密码模式缺少 salt');
  session.authMode = authMode;
  session.state = 'challenging';
  send(session.controllerWs, { type: 'auth_challenge', sessionId: session.sessionId, authMode, salt, nonce });
}

function handleAuthProof(ws, msg) {
  const meta = wsMeta.get(ws);
  if (!meta || meta.role !== 'controller' || !meta.sessionId) return fail(ws, 'not_controller', '只有控制端可以提交认证');
  const session = sessions.get(meta.sessionId);
  if (!session || session.controllerWs !== ws) return fail(ws, 'no_session', '会话不存在');
  if (typeof msg.proof !== 'string' || !msg.proof) return fail(ws, 'bad_proof', '缺少认证证明');
  send(session.host.ws, { type: 'auth_proof', sessionId: session.sessionId, proof: msg.proof });
}

function handleAuthResult(ws, msg) {
  const meta = wsMeta.get(ws);
  if (!meta || meta.role !== 'host') return fail(ws, 'not_host', '只有被控端可以返回认证结果');
  const session = sessions.get(String(msg.sessionId || ''));
  if (!session || session.host.machineId !== meta.machineId) return fail(ws, 'no_session', '会话不存在');
  const ok = msg.ok === true;
  const message = typeof msg.message === 'string' ? msg.message.slice(0, 200) : '';
  send(session.controllerWs, { type: 'auth_result', sessionId: session.sessionId, ok, message });
  if (ok) {
    session.state = 'active';
    send(session.host.ws, {
      type: 'controller_joined',
      sessionId: session.sessionId,
      name: session.controllerName,
      remote: session.remote,
      active: activeCount(session.host),
    });
    send(session.controllerWs, { type: 'connected', sessionId: session.sessionId, machineId: session.machineId });
    log(`session ${session.sessionId.slice(0, 8)} active for ${session.machineId} active=${activeCount(session.host)}`);
  } else {
    log(`session ${session.sessionId.slice(0, 8)} auth failed for ${session.machineId}`);
    removeSession(session.sessionId, { reason: 'auth_failed', notifyHost: false, notifyController: false });
  }
}

function handleSignal(ws, msg) {
  const meta = wsMeta.get(ws);
  if (!meta) return fail(ws, 'not_registered', '连接尚未注册');
  const session = sessions.get(String(msg.sessionId || ''));
  if (!session) return fail(ws, 'no_session', '会话不存在');
  if (session.state !== 'active') return fail(ws, 'not_authenticated', '会话尚未通过认证');
  const data = msg.data;
  if (!data || typeof data !== 'object') return fail(ws, 'bad_signal', '信令内容必须是对象');
  if (meta.role === 'host' && session.host.machineId === meta.machineId) {
    send(session.controllerWs, { type: 'signal', sessionId: session.sessionId, data });
  } else if (meta.role === 'controller' && session.controllerWs === ws) {
    send(session.host.ws, { type: 'signal', sessionId: session.sessionId, data });
  } else {
    fail(ws, 'not_participant', '不是该会话的参与者');
  }
}

function handleDisconnect(ws, msg) {
  const meta = wsMeta.get(ws);
  if (!meta) return;
  const sessionId = String(msg.sessionId || meta.sessionId || '');
  const session = sessions.get(sessionId);
  if (!session) return;
  if (meta.role === 'host' && session.host.machineId === meta.machineId) {
    removeSession(sessionId, { reason: 'host_disconnected', notifyController: true });
  } else if (meta.role === 'controller' && session.controllerWs === ws) {
    removeSession(sessionId, { reason: 'controller_disconnected', notifyHost: true });
  }
}

function onConnection(ws, req) {
  ws.isAlive = true;
  ws.on('pong', () => { ws.isAlive = true; });
  ws.on('message', (raw) => {
    let msg;
    try {
      msg = JSON.parse(raw.toString('utf8'));
    } catch {
      return fail(ws, 'bad_json', '消息不是合法 JSON');
    }
    if (!msg || typeof msg.type !== 'string') return fail(ws, 'bad_message', '缺少 type');

    switch (msg.type) {
      case 'ping':
        return send(ws, { type: 'pong', t: msg.t });
      case 'host_register':
        return handleHostRegister(ws, msg);
      case 'host_update':
        return handleHostUpdate(ws, msg);
      case 'controller_connect':
        return handleControllerConnect(ws, msg, req);
      case 'auth_challenge':
        return handleAuthChallenge(ws, msg);
      case 'auth_proof':
        return handleAuthProof(ws, msg);
      case 'auth_result':
        return handleAuthResult(ws, msg);
      case 'signal':
        return handleSignal(ws, msg);
      case 'disconnect':
        return handleDisconnect(ws, msg);
      default:
        return fail(ws, 'unknown_type', `未知消息类型: ${msg.type}`);
    }
  });

  ws.on('close', () => {
    const meta = wsMeta.get(ws);
    if (!meta) return;
    if (meta.role === 'host') {
      const host = hosts.get(meta.machineId);
      if (host && host.ws === ws) {
        hosts.delete(meta.machineId);
        for (const sessionId of [...host.sessions.keys()]) {
          const session = sessions.get(sessionId);
          if (session) {
            send(session.controllerWs, { type: 'peer_left', sessionId, reason: 'host_offline' });
            try { session.controllerWs.close(4001, 'host_offline'); } catch { /* ignore */ }
            sessions.delete(sessionId);
            const cmeta = wsMeta.get(session.controllerWs);
            if (cmeta) cmeta.sessionId = undefined;
          }
        }
        host.sessions.clear();
        log(`host offline ${meta.machineId} total=${hosts.size}`);
      }
    } else if (meta.role === 'controller' && meta.sessionId) {
      const session = sessions.get(meta.sessionId);
      if (session && session.controllerWs === ws) {
        removeSession(meta.sessionId, { reason: 'controller_disconnected', notifyHost: true });
      }
    }
  });
  ws.on('error', () => { /* close handler cleans up */ });
}

const requestHandler = (req, res) => {
  if (req.method === 'GET' && req.url === '/health') {
    const body = JSON.stringify({
      ok: true,
      service: 'hzh-remote-signaling',
      version: '0.1.0',
      uptimeSec: Math.floor((Date.now() - startedAt) / 1000),
      hosts: hosts.size,
      sessions: sessions.size,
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

const wss = new WebSocketServer({ noServer: true, maxPayload: MAX_PAYLOAD });
server.on('upgrade', (req, socket, head) => {
  const pathname = new URL(req.url, 'http://localhost').pathname;
  if (pathname !== WS_PATH) {
    socket.write('HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\n');
    socket.destroy();
    return;
  }
  wss.handleUpgrade(req, socket, head, (ws) => onConnection(ws, req));
});

const heartbeat = setInterval(() => {
  for (const ws of wss.clients) {
    if (ws.isAlive === false) { ws.terminate(); continue; }
    ws.isAlive = false;
    try { ws.ping(); } catch { /* ignore */ }
  }
}, 30_000);

server.on('error', (error) => {
  log(`listen failed: ${error.code || error.message}`);
  process.exit(1);
});
server.listen(PORT, HOST, () => {
  const proto = TLS_CERT && TLS_KEY ? 'wss' : 'ws';
  log(`hzh-remote signaling listening on ${proto}://${HOST}:${PORT}${WS_PATH}`);
});

function shutdown() {
  clearInterval(heartbeat);
  for (const ws of wss.clients) { try { ws.close(1001, 'server_shutdown'); } catch { /* ignore */ } }
  server.close(() => process.exit(0));
  setTimeout(() => process.exit(0), 1000).unref();
}
process.on('SIGINT', shutdown);
process.on('SIGTERM', shutdown);
