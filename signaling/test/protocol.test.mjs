import { spawn } from 'node:child_process';
import { createRequire } from 'node:module';
import crypto from 'node:crypto';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import assert from 'node:assert/strict';

const require = createRequire(import.meta.url);
const WebSocket = require('ws');
const __dirname = path.dirname(fileURLToPath(import.meta.url));

const PBKDF2_ITERATIONS = 120000;

class Client {
  constructor(url) {
    this.ws = new WebSocket(url);
    this.queue = [];
    this.waiters = [];
    this.closedCode = null;
    this.ws.on('message', (data) => {
      const msg = JSON.parse(data.toString('utf8'));
      const idx = this.waiters.findIndex((w) => w.pred(msg));
      if (idx >= 0) {
        const [w] = this.waiters.splice(idx, 1);
        clearTimeout(w.timer);
        w.resolve(msg);
      } else {
        this.queue.push(msg);
      }
    });
    this.ws.on('close', (code) => {
      this.closedCode = code;
      for (const w of this.waiters.splice(0)) {
        clearTimeout(w.timer);
        w.reject(new Error(`socket closed (${code}) while waiting; queue=${JSON.stringify(this.queue)}`));
      }
    });
  }
  open() {
    return new Promise((resolve, reject) => {
      if (this.ws.readyState === WebSocket.OPEN) return resolve();
      this.ws.once('open', resolve);
      this.ws.once('error', reject);
    });
  }
  send(obj) { this.ws.send(JSON.stringify(obj)); }
  next(pred = () => true, timeoutMs = 4000) {
    const idx = this.queue.findIndex(pred);
    if (idx >= 0) return Promise.resolve(this.queue.splice(idx, 1)[0]);
    return new Promise((resolve, reject) => {
      const waiter = {
        pred,
        resolve,
        reject,
        timer: setTimeout(() => {
          this.waiters = this.waiters.filter((x) => x !== waiter);
          reject(new Error(`timeout waiting for message; queue=${JSON.stringify(this.queue)}`));
        }, timeoutMs),
      };
      this.waiters.push(waiter);
    });
  }
  close() { try { this.ws.close(); } catch { /* ignore */ } }
  waitClosed(timeoutMs = 3000) {
    if (this.closedCode !== null) return Promise.resolve(this.closedCode);
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => reject(new Error('timeout waiting for close')), timeoutMs);
      this.ws.once('close', (code) => { clearTimeout(timer); resolve(code); });
    });
  }
}

function b64(buf) { return buf.toString('base64'); }
function nonce() { return b64(crypto.randomBytes(16)); }
function salt() { return b64(crypto.randomBytes(16)); }
function keyProof(key, nonceB64) {
  return crypto.createHmac('sha256', Buffer.from(key, 'utf8'))
    .update(Buffer.from(nonceB64, 'base64')).digest('base64');
}
function passwordProof(password, saltB64, nonceB64) {
  const key = crypto.pbkdf2Sync(password, Buffer.from(saltB64, 'base64'), PBKDF2_ITERATIONS, 32, 'sha256');
  return crypto.createHmac('sha256', key).update(Buffer.from(nonceB64, 'base64')).digest('base64');
}

async function waitHealth(port) {
  for (let i = 0; i < 50; i++) {
    try {
      const r = await fetch(`http://127.0.0.1:${port}/health`);
      if (r.ok) return await r.json();
    } catch { /* retry */ }
    await new Promise((r) => setTimeout(r, 100));
  }
  throw new Error('signaling server did not become healthy');
}

async function main() {
  const port = 19000 + Math.floor(Math.random() * 2000);
  const wsUrl = `ws://127.0.0.1:${port}/ws`;
  const serverFile = process.env.SIGNALING_SERVER || path.join(__dirname, '..', 'server.mjs');
  const child = spawn(process.execPath, [serverFile], {
    env: { ...process.env, PORT: String(port), HOST: '127.0.0.1', WS_PATH: '/ws' },
    stdio: ['ignore', 'pipe', 'pipe'],
  });
  let serverLog = '';
  child.stdout.on('data', (d) => { serverLog += d.toString(); });
  child.stderr.on('data', (d) => { serverLog += d.toString(); });

  try {
    const health = await waitHealth(port);
    assert.equal(health.ok, true);
    assert.equal(health.hosts, 0);
    console.log('[ok] health endpoint');

    const host = new Client(wsUrl);
    await host.open();
    host.send({ type: 'host_register', v: 1, machineId: '12345678', authMode: 'key', name: 'TEST-PC', version: '0.1.0' });
    const reg = await host.next((m) => m.type === 'host_registered');
    assert.equal(reg.machineId, '12345678');
    assert.equal(reg.maxControllers, 8);
    console.log('[ok] host register');

    const dup = new Client(wsUrl);
    await dup.open();
    dup.send({ type: 'host_register', v: 1, machineId: '12345678', authMode: 'key' });
    const dupErr = await dup.next((m) => m.type === 'error');
    assert.equal(dupErr.code, 'machine_taken');
    dup.close();
    console.log('[ok] duplicate machineId rejected');

    // ---- key mode ----
    const c1 = new Client(wsUrl);
    await c1.open();
    c1.send({ type: 'controller_connect', v: 1, machineId: '12345678', name: 'CTRL-1' });
    const req1 = await host.next((m) => m.type === 'connect_request');
    const pend1 = await c1.next((m) => m.type === 'connect_pending');
    assert.equal(req1.sessionId, pend1.sessionId);
    assert.equal(req1.name, 'CTRL-1');

    const n1 = nonce();
    host.send({ type: 'auth_challenge', sessionId: req1.sessionId, authMode: 'key', salt: '', nonce: n1 });
    const ch1 = await c1.next((m) => m.type === 'auth_challenge');
    assert.equal(ch1.authMode, 'key');
    assert.equal(ch1.nonce, n1);
    c1.send({ type: 'auth_proof', sessionId: req1.sessionId, proof: keyProof('87654321', ch1.nonce) });
    const proof1 = await host.next((m) => m.type === 'auth_proof');
    assert.equal(proof1.sessionId, req1.sessionId);
    assert.equal(proof1.proof, keyProof('87654321', n1));
    host.send({ type: 'auth_result', sessionId: req1.sessionId, ok: true });
    const ar1 = await c1.next((m) => m.type === 'auth_result');
    assert.equal(ar1.ok, true);
    const conn1 = await c1.next((m) => m.type === 'connected');
    assert.equal(conn1.machineId, '12345678');
    const joined1 = await host.next((m) => m.type === 'controller_joined');
    assert.equal(joined1.active, 1);
    console.log('[ok] key challenge/auth + connected');

    // ---- signal relay ----
    c1.send({ type: 'signal', sessionId: req1.sessionId, data: { kind: 'offer', sdp: 'v=0-test' } });
    const sigToHost = await host.next((m) => m.type === 'signal' && m.sessionId === req1.sessionId);
    assert.equal(sigToHost.data.kind, 'offer');
    host.send({ type: 'signal', sessionId: req1.sessionId, data: { kind: 'answer', sdp: 'v=0-answer' } });
    const sigToCtrl = await c1.next((m) => m.type === 'signal' && m.sessionId === req1.sessionId);
    assert.equal(sigToCtrl.data.kind, 'answer');
    console.log('[ok] SDP/ICE signal relay both ways');

    // ---- password mode + second controller ----
    const c2 = new Client(wsUrl);
    await c2.open();
    c2.send({ type: 'controller_connect', v: 1, machineId: '12345678', name: 'CTRL-2' });
    const req2 = await host.next((m) => m.type === 'connect_request' && m.name === 'CTRL-2');
    await c2.next((m) => m.type === 'connect_pending');
    const salt2 = salt();
    const n2 = nonce();
    host.send({ type: 'auth_challenge', sessionId: req2.sessionId, authMode: 'password', salt: salt2, nonce: n2 });
    const ch2 = await c2.next((m) => m.type === 'auth_challenge');
    assert.equal(ch2.authMode, 'password');
    assert.equal(ch2.salt, salt2);
    c2.send({ type: 'auth_proof', sessionId: req2.sessionId, proof: passwordProof('pass-1234', ch2.salt, ch2.nonce) });
    const proof2 = await host.next((m) => m.type === 'auth_proof' && m.sessionId === req2.sessionId);
    assert.equal(proof2.proof, passwordProof('pass-1234', salt2, n2));
    host.send({ type: 'auth_result', sessionId: req2.sessionId, ok: true });
    const conn2 = await c2.next((m) => m.type === 'connected');
    assert.equal(conn2.sessionId, req2.sessionId);
    const joined2 = await host.next((m) => m.type === 'controller_joined' && m.sessionId === req2.sessionId);
    assert.equal(joined2.active, 2);
    console.log('[ok] password challenge/auth + multiple controllers');

    // ---- wrong proof -> auth_result false -> session removed, can reconnect ----
    const c3 = new Client(wsUrl);
    await c3.open();
    c3.send({ type: 'controller_connect', v: 1, machineId: '12345678', name: 'CTRL-3' });
    const req3 = await host.next((m) => m.type === 'connect_request' && m.name === 'CTRL-3');
    await c3.next((m) => m.type === 'connect_pending');
    const n3 = nonce();
    host.send({ type: 'auth_challenge', sessionId: req3.sessionId, authMode: 'key', salt: '', nonce: n3 });
    const ch3 = await c3.next((m) => m.type === 'auth_challenge');
    c3.send({ type: 'auth_proof', sessionId: req3.sessionId, proof: keyProof('00000000', ch3.nonce) });
    const proof3 = await host.next((m) => m.type === 'auth_proof' && m.sessionId === req3.sessionId);
    assert.notEqual(proof3.proof, keyProof('87654321', n3));
    host.send({ type: 'auth_result', sessionId: req3.sessionId, ok: false, message: '密钥错误' });
    const ar3 = await c3.next((m) => m.type === 'auth_result');
    assert.equal(ar3.ok, false);
    assert.equal(ar3.message, '密钥错误');
    c3.send({ type: 'signal', sessionId: req3.sessionId, data: { kind: 'offer' } });
    const err3 = await c3.next((m) => m.type === 'error');
    assert.equal(err3.code, 'no_session');
    // reconnect with same websocket after failed auth
    c3.send({ type: 'controller_connect', v: 1, machineId: '12345678', name: 'CTRL-3b' });
    const req3b = await host.next((m) => m.type === 'connect_request' && m.name === 'CTRL-3b');
    assert.ok(req3b.sessionId);
    c3.close();
    const left3 = await host.next((m) => m.type === 'peer_left' && m.sessionId === req3b.sessionId);
    assert.equal(left3.reason, 'controller_disconnected');
    console.log('[ok] wrong proof rejected, session removed, reconnect works');

    // ---- controller disconnect ----
    c1.send({ type: 'disconnect', sessionId: req1.sessionId });
    const left1 = await host.next((m) => m.type === 'peer_left' && m.sessionId === req1.sessionId);
    assert.equal(left1.reason, 'controller_disconnected');
    console.log('[ok] controller disconnect notifies host');

    // ---- host offline ----
    const c4 = new Client(wsUrl);
    await c4.open();
    c4.send({ type: 'controller_connect', v: 1, machineId: '99999999' });
    const offline = await c4.next((m) => m.type === 'error');
    assert.equal(offline.code, 'host_offline');
    c4.close();
    console.log('[ok] unknown machineId -> host_offline');

    // ---- host close notifies remaining controllers ----
    host.close();
    const left2 = await c2.next((m) => m.type === 'peer_left' && m.sessionId === req2.sessionId);
    assert.equal(left2.reason, 'host_offline');
    const code2 = await c2.waitClosed();
    assert.equal(code2, 4001);
    c1.close();
    console.log('[ok] host offline closes controllers with peer_left');

    const health2 = await (await fetch(`http://127.0.0.1:${port}/health`)).json();
    assert.equal(health2.hosts, 0);
    assert.equal(health2.sessions, 0);
    console.log('[ok] cleanup leaves no stale hosts/sessions');
    console.log('all signaling tests passed');
  } catch (error) {
    console.error('TEST FAILED:', error);
    console.error('--- server log ---\n' + serverLog);
    process.exitCode = 1;
  } finally {
    child.kill('SIGTERM');
  }
}

await main();
