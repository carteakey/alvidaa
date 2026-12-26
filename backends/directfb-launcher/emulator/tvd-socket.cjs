'use strict';
// Offline emulator implementation of the alvidaa-tvd.sock IPC protocol (v1)
// and the fmtv-pipe scene-pipe bridge, matching launcher_protocol.hpp and
// fmtv_pipe_host.hpp so external launchers test identically offline and on TV.

const fs = require('node:fs');
const net = require('node:net');
const path = require('node:path');
const crypto = require('node:crypto');
const {spawn} = require('node:child_process');
const {EventEmitter} = require('node:events');
const {createInterface} = require('node:readline');

const PROTOCOL_VERSION = 1;
const VALID_RENDERERS = new Set(['directfb', 'sdl2', 'fmtv-pipe']);
const LAUNCHER_ID_RE = /^[a-z0-9][a-z0-9_-]{0,47}$/;
const DEFAULT_CAPABILITIES = [
  'hello',
  'frame.ready',
  'catalog.list',
  'inputs.list',
  'settings.get',
  'settings.set',
  'settings.open_stock',
  'launchers.list',
  'launcher.select',
  'app.launch',
  'input.switch',
  'events.push',
];

function isSafeRelPath(rel) {
  if (typeof rel !== 'string' || !rel || rel.length > 160 || rel.startsWith('/')) return false;
  if (/[\x00-\x1f\x7f\\]/.test(rel)) return false;
  return rel.split('/').every(seg => seg.length > 0 && seg !== '..');
}

function scanLaunchersDir(launchersDir) {
  const result = [{
    id: 'default',
    name: 'Alvidaa (Built-in)',
    renderer: 'directfb',
    minProtocol: 1,
    builtin: true,
  }];
  if (!launchersDir || !fs.existsSync(launchersDir)) return result;
  const rootReal = fs.realpathSync(launchersDir);
  for (const name of fs.readdirSync(rootReal).sort()) {
    if (!LAUNCHER_ID_RE.test(name) || name === 'default' || name === 'builtin') continue;
    const dir = path.join(rootReal, name);
    try {
      const dst = fs.lstatSync(dir);
      if (!dst.isDirectory()) continue;
      const dirReal = fs.realpathSync(dir);
      if (!dirReal.startsWith(rootReal + path.sep)) continue;
      const raw = fs.readFileSync(path.join(dirReal, 'launcher.json'), 'utf8');
      const doc = JSON.parse(raw);
      if (!doc || typeof doc !== 'object') continue;
      if (doc.schema !== undefined && doc.schema !== 1) continue;
      if (doc.id !== name || typeof doc.name !== 'string' || !doc.name) continue;
      if (!VALID_RENDERERS.has(doc.renderer)) continue;
      if (!Number.isInteger(doc.minProtocol) || doc.minProtocol < 1 || doc.minProtocol > PROTOCOL_VERSION) continue;
      if (!isSafeRelPath(doc.exec)) continue;
      const execAbs = fs.realpathSync(path.join(dirReal, doc.exec));
      if (!execAbs.startsWith(dirReal + path.sep)) continue;
      const est = fs.lstatSync(execAbs);
      if (!est.isFile() || !(est.mode & 0o111)) continue;
      if (doc.sha256 !== undefined) {
        if (typeof doc.sha256 !== 'string' || !/^[0-9a-f]{64}$/.test(doc.sha256)) continue;
        const actual = crypto.createHash('sha256').update(fs.readFileSync(execAbs)).digest('hex');
        if (actual !== doc.sha256) continue;
      }
      result.push({
        id: doc.id,
        name: doc.name,
        description: typeof doc.description === 'string' ? doc.description : undefined,
        renderer: doc.renderer,
        minProtocol: doc.minProtocol,
        builtin: false,
        execAbs,
        args: Array.isArray(doc.args) ? doc.args.map(String) : [],
        sha256: doc.sha256,
      });
    } catch {
      // Skip invalid or untrusted manifests.
    }
  }
  return result;
}

class TvdSocketServer extends EventEmitter {
  constructor({socketPath, handlers}={}) {
    super();
    this.socketPath = socketPath;
    this.handlers = handlers || {};
    this.server = null;
    this.clients = new Set();
  }

  async start() {
    if (!this.socketPath) return;
    try { fs.unlinkSync(this.socketPath); } catch {}
    this.server = net.createServer(sock => this._onClient(sock));
    await new Promise((resolve, reject) => {
      this.server.once('error', reject);
      this.server.listen(this.socketPath, () => {
        this.server.removeListener('error', reject);
        resolve();
      });
    });
    fs.chmodSync(this.socketPath, 0o600);
  }

  _onClient(sock) {
    this.clients.add(sock);
    sock.setEncoding('utf8');
    let buf = '';
    sock.on('data', chunk => {
      buf += chunk;
      if (buf.length > 131072) { sock.destroy(); return; }
      let nl;
      while ((nl = buf.indexOf('\n')) !== -1) {
        const line = buf.slice(0, nl).replace(/\r$/, '');
        buf = buf.slice(nl + 1);
        if (!line) continue;
        this._handleLine(sock, line);
      }
    });
    sock.on('close', () => this.clients.delete(sock));
    sock.on('error', () => this.clients.delete(sock));
  }

  async _handleLine(sock, line) {
    let req;
    try { req = JSON.parse(line); } catch {
      this._send(sock, {jsonrpc: '2.0', id: null, error: {code: -32700, message: 'parse error'}});
      return;
    }
    const id = req.id !== undefined ? req.id : null;
    const method = req.method;
    const params = (req.params && typeof req.params === 'object') ? req.params : {};
    try {
      const result = await this.dispatch(method, params);
      this._send(sock, {jsonrpc: '2.0', id, result});
    } catch (err) {
      this._send(sock, {jsonrpc: '2.0', id, error: {code: -32000, message: err.message || String(err)}});
    }
  }

  async dispatch(method, params={}) {
    if (method === 'hello') {
      const base = {
        protocolVersion: PROTOCOL_VERSION,
        minProtocol: 1,
        server: 'alvidaa-tvd',
        mode: 'emulator',
        capabilities: DEFAULT_CAPABILITIES,
      };
      return this.handlers.hello ? {...base, ...(await this.handlers.hello(params))} : base;
    }
    const fn = this.handlers[method];
    if (typeof fn !== 'function') throw new Error(`unknown method: ${method}`);
    return await fn(params);
  }

  broadcast(event, params={}) {
    const payload = JSON.stringify({jsonrpc: '2.0', event, params}) + '\n';
    for (const sock of this.clients) {
      if (!sock.destroyed) sock.write(payload);
    }
  }

  _send(sock, obj) {
    if (!sock.destroyed) sock.write(JSON.stringify(obj) + '\n');
  }

  async close() {
    for (const sock of this.clients) sock.destroy();
    this.clients.clear();
    if (this.server) {
      await new Promise(resolve => this.server.close(() => resolve()));
      this.server = null;
    }
    if (this.socketPath) {
      try { fs.unlinkSync(this.socketPath); } catch {}
    }
  }
}

class EmulatorFmtvPipeHost extends EventEmitter {
  constructor({execPath, args=[], env={}}) {
    super();
    this.execPath = execPath;
    this.args = args;
    this.env = env;
    this.child = null;
    this.frames = [];
  }

  start(initPayload) {
    this.child = spawn(this.execPath, this.args, {
      stdio: ['pipe', 'pipe', 'pipe'],
      env: {...process.env, ...this.env},
    });
    const rl = createInterface({input: this.child.stdout});
    rl.on('line', line => {
      if (!line.trim()) return;
      let msg;
      try { msg = JSON.parse(line); } catch {
        this.emit('error', new Error('malformed fmtv-pipe JSON'));
        return;
      }
      if (msg.type === 'frame' && Array.isArray(msg.commands) && msg.commands.length > 0) {
        this.frames.push(msg);
        this.emit('frame', msg);
      } else if (msg.type === 'action' && typeof msg.method === 'string') {
        this.emit('action', msg);
      }
    });
    this.child.on('close', (code, sig) => this.emit('exit', {code, signal: sig}));
    this.send({type: 'init', protocolVersion: PROTOCOL_VERSION, width: 1920, height: 1080, ...initPayload});
  }

  send(obj) {
    if (this.child && !this.child.stdin.destroyed) {
      this.child.stdin.write(JSON.stringify(obj) + '\n');
    }
  }

  sendKey(key, action='tap') { this.send({type: 'key', key, action}); }
  sendEvent(event, params={}) { this.send({type: 'event', event, params}); }

  async stop() {
    if (!this.child) return;
    const child = this.child;
    this.child = null;
    try { child.stdin.write(JSON.stringify({type: 'shutdown'}) + '\n'); child.stdin.end(); } catch {}
    await new Promise(resolve => {
      const t = setTimeout(() => { try { child.kill('SIGKILL'); } catch {} resolve(); }, 1500);
      child.once('close', () => { clearTimeout(t); resolve(); });
    });
  }
}

module.exports = {
  PROTOCOL_VERSION,
  DEFAULT_CAPABILITIES,
  scanLaunchersDir,
  TvdSocketServer,
  EmulatorFmtvPipeHost,
};
