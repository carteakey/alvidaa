'use strict';
/* root-channel.cjs - the root lane for a TV that has no SSH server.
 *
 * The reference model had dropbear, so every host-side tool spoke SSH
 * (native-install.cjs, deploy-check.cjs). The 55M650ME has neither OpenSSH
 * nor dropbear: its only root lane is vidaa-su, the static armv7 daemon
 * the boot hook starts on port 2323. It hands the socket straight to an
 * interactive shell, which means the shell echoes the command it is given
 * and prints a prompt - so a naive read returns the command text mixed into
 * the output, and md5sum would parse as "sh-3.2#".
 *
 * Two lanes, in order of preference:
 *
 *   1. the daemon's command lane (TCP 2324): a tiny line protocol with
 *      EXEC, EXECIN, PULL and PUSH. File transfer is raw bytes, so nothing
 *      is base64-encoded and nothing goes through a shell. This is the fast
 *      path, and it is what the installer uses when it is there.
 *
 *   2. the shell lane (TCP 2323): every command runs inside the interactive
 *      shell, so the transport has to frame the output with markers the
 *      shell's echo cannot spell out, and a file upload has to travel as
 *      base64 chunks (one chunk per command: the shell's line limit and
 *      its quadratic echo make a single huge line unusable).
 *
 * The host-side API is synchronous, because the installer is: node has no
 * synchronous socket API, so each call runs this same file as a one-shot
 * worker (node root-channel.cjs --worker ...) and reads its JSON answer.
 * The worker picks the lane; the caller never has to know which one served
 * the call.
 */
const net = require('node:net');
const dgram = require('node:dgram');
const crypto = require('node:crypto');
const cp = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const DEFAULT_SU_PORT = 2323;
const DEFAULT_CMD_PORT = 2324;
const DEFAULT_WAKE_PORT = 2325;
const DEFAULT_TIMEOUT_MS = 120000;

function suPort(opts) {
  return Number(opts.suPort) || DEFAULT_SU_PORT;
}

function cmdPort(opts) {
  return Number(opts.cmdPort) || DEFAULT_CMD_PORT;
}

function wakePort(opts) {
  return Number(opts.wakePort) || DEFAULT_WAKE_PORT;
}

/* --- the token: the secret the daemon wants us to prove we hold -------- */

/* The shared secret, as bytes. It is read from a file, never from argv:
 * argv is world readable in /proc. */
function secret(opts) {
  const file = opts.tokenFile || path.join(os.homedir(), '.config', 'vidaa-su', 'token');
  let text;
  try {
    text = fs.readFileSync(file, 'utf8').trim();
  } catch (error) {
    return null;
  }
  if (!/^[0-9a-fA-F]+$/.test(text) || text.length < 32) return null;
  return Buffer.from(text, 'hex');
}

/* The answer to the daemon's challenge: HMAC-SHA256 over the nonce. The
 * secret itself never crosses the wire. */
function authAnswer(key, challenge) {
  return crypto.createHmac('sha256', key).update('vidaa-su-v1 ' + challenge).digest('hex');
}

/* The handshake: the daemon sends a fresh nonce, we answer with the HMAC
 * over it, and it says AUTHOK. A captured answer is worth nothing - the
 * nonce is new every time. */
function authenticate(socket, opts) {
  const key = secret(opts);
  if (!key) {
    return Promise.reject(new Error(
      'no token for the root lane: put one at ~/.config/vidaa-su/token or pass --token-file'));
  }
  return new Promise((resolve, reject) => {
    let buffer = '';
    let stage = 0;
    const timer = setTimeout(() => {
      socket.removeListener('data', onData);
      reject(new Error('the lane did not answer the token challenge'));
    }, 15000);
    function onData(chunk) {
      buffer += chunk.toString('utf8');
      const at = buffer.indexOf('\n');
      if (at < 0) return;
      const line = buffer.slice(0, at).trim();
      buffer = buffer.slice(at + 1);
      if (stage === 0) {
        if (!line.startsWith('CHALLENGE ')) {
          clearTimeout(timer);
          socket.removeListener('data', onData);
          reject(new Error('the lane did not ask for a token: ' + line));
          return;
        }
        socket.write('AUTH ' + authAnswer(key, line.slice('CHALLENGE '.length).trim()) + '\n');
        stage = 1;
        return;
      }
      clearTimeout(timer);
      socket.removeListener('data', onData);
      if (line !== 'AUTHOK') {
        reject(new Error('the lane refused the token: ' + line));
        return;
      }
      resolve(buffer);
    }
    socket.on('data', onData);
    socket.on('error', error => { clearTimeout(timer); reject(error); });
  });
}

/* Knock on the wake port: the lane is asleep and this is what opens it
 * again.
 *
 * The knock is a challenge and an answer: the daemon hands out a fresh
 * nonce, and the answer is the token's HMAC over it. Nothing about the
 * wall clock is involved, so a TV whose clock has not been set yet still
 * takes a knock - and the answer is worth nothing twice, because the
 * nonce is dropped the moment it is answered. */
function knock(opts) {
  const key = secret(opts);
  if (!key) return Promise.resolve(false);
  return new Promise(resolve => {
    const socket = dgram.createSocket('udp4');
    let done = false;
    const finish = value => {
      if (done) return;
      done = true;
      try { socket.close(); } catch (_) { /* already closed */ }
      resolve(value);
    };
    socket.on('error', () => finish(false));
    socket.on('message', message => {
      const text = message.toString().trim();
      if (text.startsWith('WAKE-NONCE ')) {
        const nonce = text.slice('WAKE-NONCE '.length).trim();
        const mac = crypto.createHmac('sha256', key)
          .update('vidaa-su-wake ' + nonce)
          .digest('hex');
        socket.send(Buffer.from('WAKE ' + nonce + ' ' + mac + '\n'));
        return;
      }
      if (text.startsWith('WAKE-OK')) {
        finish(true);
        return;
      }
      finish(false);
    });
    socket.connect(wakePort(opts), opts.host, () => {
      socket.send(Buffer.from('WAKE-REQ\n'));
    });
    setTimeout(() => finish(false), 5000);
  });
}

function token() {
  return crypto.randomBytes(6).toString('hex');
}

/* Wait, without blocking the event loop. */
function delay(ms) {
  return new Promise(resolve => setTimeout(resolve, ms));
}

/* The lane sleeps when nobody uses it: it closes the listeners, so the
 * port is not there at all and the kernel refuses the connection.  A
 * refusal is what "asleep" looks like from out here - it is not a
 * broken lane, and it is the one failure a knock can fix. */
function isAsleep(error) {
  return Boolean(error) && error.asleep === true;
}

/* --- the command lane (inside the worker) ------------------------------ */

function connectCmdOnce(opts) {
  return new Promise((resolve, reject) => {
    const socket = net.connect({ host: opts.host, port: cmdPort(opts) });
    socket.setNoDelay(true);
    // A lane that stops talking must not hang the worker for ever: the
    // timeout tears the socket down and the shell lane takes over.
    socket.setTimeout(DEFAULT_TIMEOUT_MS, () => socket.destroy());
    // A port with no firewall rule is DROPPED, not refused: the SYN
    // goes nowhere and the connect sits there until the timeout - and
    // 'close' is the only event that ends it.  Without this the
    // promise never settles, the fallback lane never runs, and the
    // caller waits for ever.  Five seconds is plenty on the LAN.
    const timer = setTimeout(() => {
      socket.destroy();
      reject(new Error('the command lane did not answer on ' + opts.host + ':' + cmdPort(opts)));
    }, 5000);
    socket.once('connect', () => { clearTimeout(timer); resolve(socket); });
    socket.once('error', error => { clearTimeout(timer); reject(error); });
    socket.once('close', () => {
      clearTimeout(timer);
      reject(new Error('the command lane closed before it answered'));
    });
  });
}

/* Connect to the command lane and prove we hold the token.
 *
 * The lane sleeps when nobody uses it, and then the port is not there at
 * all: a refused connection means "asleep", not "broken". So the client
 * knocks on the wake port and tries again - the knock carries the token's
 * HMAC, so only this host can wake it.
 *
 * The two failures are not the same and must not be treated the same: a
 * *refused connection* means the lane is asleep, and the knock is what
 * opens it; a *refused token* means the lane is awake and does not trust
 * us, and knocking again changes nothing. So the knock belongs to the
 * first, not the second.
 */
async function connectCmd(opts) {
  // No token, no lane: say so before the connection fails with a refusal
  // that means nothing to the reader.
  if (!secret(opts)) {
    throw new Error(
      'no token for the root lane: put one at ~/.config/vidaa-su/token or pass --token-file');
  }
  let lastError = null;
  for (let attempt = 0; attempt < 5; attempt++) {
    let socket = null;
    try {
      socket = await connectCmdOnce(opts);
    } catch (error) {
      lastError = error;
      if (attempt === 4) break;
      // A refused connection means the lane is asleep: the knock is what
      // opens it. The lane needs a moment to bind itself again, so the
      // wait is not a single try.
      await knock(opts);
      await delay(1500);
      continue;
    }
    try {
      await authenticate(socket, opts);
      return socket;
    } catch (error) {
      socket.destroy();
      throw error;
    }
  }
  throw lastError || new Error('the command lane did not answer');
}

/* Read framed answers: "OK <exit> <bytes>\n" and then exactly <bytes>
 * bytes. "ERR <message>\n" is an error. The body arrives after the header,
 * so the reader waits for both. */
function makeReader(socket) {
  let buffer = Buffer.alloc(0);
  let pending = null;

  function fail(error) {
    if (!pending) return;
    const waiter = pending;
    pending = null;
    waiter.reject(error);
  }

  function pump() {
    if (!pending) return;
    const at = buffer.indexOf(0x0a);
    if (at < 0) return;
    const line = buffer.slice(0, at).toString('utf8').trim();
    const fields = line.split(/\s+/);
    if (fields[0] === 'ERR') {
      const waiter = pending;
      pending = null;
      buffer = buffer.slice(at + 1);
      waiter.reject(new Error(line.slice(4)));
      return;
    }
    if (fields[0] !== 'OK' || fields.length < 3) {
      const waiter = pending;
      pending = null;
      waiter.reject(new Error('bad reply from the command lane: ' + line));
      return;
    }
    const length = Number(fields[2]);
    const rest = buffer.slice(at + 1);
    if (rest.length < length) return; // the body is still coming
    const body = rest.slice(0, length);
    buffer = rest.slice(length);
    const waiter = pending;
    pending = null;
    waiter.resolve({ status: Number(fields[1]), body: body });
  }

  socket.on('data', chunk => {
    buffer = Buffer.concat([buffer, chunk]);
    pump();
  });
  socket.on('error', error => fail(error));
  socket.on('close', () => fail(new Error('the command lane closed')));

  return {
    frame() {
      return new Promise((resolve, reject) => {
        pending = { resolve, reject };
        pump();
      });
    }
  };
}

/* Run a command on the command lane. With input, the payload is sent after
 * the daemon's ready line (EXECIN). */
async function cmdExec(opts, command, stdin) {
  const socket = await connectCmd(opts);
  const reader = makeReader(socket);
  try {
    if (stdin && stdin.length) {
      socket.write('EXECIN ' + stdin.length + ' ' + command + '\n');
      await reader.frame(); // the ready line
      socket.write(stdin);
    } else {
      socket.write('EXEC ' + command + '\n');
    }
    const frame = await reader.frame();
    return { status: frame.status, body: frame.body };
  } finally {
    socket.destroy();
  }
}

/* Write a file onto the TV: raw bytes after the ready line, nothing
 * base64-encoded and nothing through a shell. */
async function cmdPush(opts, remotePath, data, mode) {
  const socket = await connectCmd(opts);
  const reader = makeReader(socket);
  try {
    const tail = mode ? ' mode=' + mode : '';
    socket.write('PUSH ' + remotePath + ' ' + data.length + tail + '\n');
    await reader.frame(); // the ready line
    socket.write(data);
    const frame = await reader.frame();
    if (frame.status !== 0) {
      throw new Error('push failed: ' + frame.body.toString('utf8').trim());
    }
    return frame.body.toString('utf8').trim();
  } finally {
    socket.destroy();
  }
}

/* Read a file off the TV: the body is raw bytes. */
async function cmdPull(opts, remotePath) {
  const socket = await connectCmd(opts);
  const reader = makeReader(socket);
  try {
    socket.write('PULL ' + remotePath + '\n');
    const frame = await reader.frame();
    if (frame.status !== 0) {
      throw new Error(
        'cannot read ' + remotePath + ': ' + frame.body.toString('utf8').trim()
      );
    }
    return frame.body;
  } finally {
    socket.destroy();
  }
}

/* --- the shell lane ---------------------------------------------------- */

/* The command, wrapped so that only its output is echoed back. The markers
 * are printed in two halves on purpose: the shell echoes the line it read,
 * and a marker spelled out in that echo would be indistinguishable from the
 * real one. The order is BEGIN, output, STATUS, exit status, END - the end
 * marker is last, so a reader that waits for it has everything. */
function framed(command, tok, stdinPath) {
  const file = '/tmp/alvidaa-rc-' + tok;
  const status = file + '-s';
  const begin = "printf '%s%s\\n' '===BEGIN' '" + tok + "==='";
  const statusMark = "printf '%s%s\\n' '===STATUS' '" + tok + "==='";
  const end = "printf '%s%s\\n' '===END' '" + tok + "==='";
  // The command travels base64-encoded and is eval'd on the TV: the
  // shell reads its input line by line, so a command with a newline in
  // it would leave the interactive shell waiting for the rest of the
  // line - and the answer would never come.  Base64 also keeps the
  // command out of the shell's echo, which is what the markers have to
  // be told apart from.
  const encoded = Buffer.from(String(command), 'utf8').toString('base64');
  const run = "eval \"$(printf '%s' '" + encoded + "' | base64 -d)\"";
  // With input, the command reads it from the decoded payload.
  const body = stdinPath
    ? '{ base64 -d < ' + stdinPath + ' | { ' + run + ' ; } ; }'
    : '{ ' + run + ' ; }';
  return body +
    ' > ' + file + ' 2>&1 ; echo $? > ' + status +
    ' ; ' + begin + ' ; cat ' + file +
    ' ; ' + statusMark + ' ; cat ' + status +
    ' ; ' + end + ' ; rm -f ' + file + ' ' + status;
}

/* One shell-lane command: connect, prove we hold the token, run it.
 * The handshake is the one the command lane uses - a single
 * implementation, so the two lanes cannot drift apart. */
function runCommandOnce(opts, command, timeoutMs, stdinPath) {
  const limit = timeoutMs || DEFAULT_TIMEOUT_MS;
  // No token, no lane: say so before the connection fails with a refusal
  // that means nothing to the reader.
  if (!secret(opts)) {
    return Promise.reject(new Error(
      'no token for the root lane: put one at ~/.config/vidaa-su/token or pass --token-file'));
  }
  const tok = token();
  const begin = '===BEGIN' + tok + '===';
  const end = '===END' + tok + '===';
  const statusMark = '===STATUS' + tok + '===';
  return new Promise((resolve, reject) => {
    const socket = net.connect({ host: opts.host, port: suPort(opts) });
    let buffer = '';
    let settled = false;
    const finish = (error, value) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      clearTimeout(connectTimer);
      try { socket.destroy(); } catch (_) { /* already gone */ }
      if (error) reject(error); else resolve(value);
    };
    const timer = setTimeout(() => {
      finish(new Error('root channel timed out after ' + limit + 'ms on ' + opts.host + ':' + suPort(opts)));
    }, limit);
    // A port with no firewall rule is DROPPED, not refused: the connect
    // sits there until the timeout, and 'close' is the only event that
    // ends it.  A connect timeout means the lane is asleep - the knock
    // is what opens it.  Five seconds is plenty on the LAN.
    const connectTimer = setTimeout(() => {
      const error = new Error('the shell lane did not answer on ' + opts.host + ':' + suPort(opts));
      error.asleep = true;
      finish(error);
    }, opts.connectTimeoutMs || 5000);
    socket.setEncoding('utf8');
    socket.on('connect', () => {
      // The daemon asks for the token first; the command goes out only
      // after it has been given.
      authenticate(socket, opts).then(() => {
        socket.write(framed(command, tok, stdinPath) + '\n');
      }, error => {
        clearTimeout(timer);
        finish(error);
      });
    });
    socket.on('data', chunk => {
      buffer += chunk;
      if (buffer.indexOf(end) < 0) return;
      clearTimeout(timer);
      finish(null, parse(buffer, begin, statusMark, end));
    });
    socket.on('error', error => {
      clearTimeout(timer);
      const wrapped = new Error(
        'root channel error on ' + opts.host + ':' + suPort(opts) + ': ' + error.message);
      // A refused connection is the lane sleeping, not a broken lane:
      // the knock is what opens it.
      if (error.code === 'ECONNREFUSED') wrapped.asleep = true;
      finish(wrapped);
    });
    socket.on('close', () => {
      clearTimeout(timer);
      // A command that ends the shell (exit, exec) closes the connection
      // without printing the end marker. If the command's output already
      // arrived, that is still a result, not a broken lane.
      const from = buffer.indexOf(begin);
      if (from >= 0) {
        const stop = buffer.indexOf(statusMark) > from ? buffer.indexOf(statusMark) : buffer.length;
        finish(null, { output: buffer.slice(from + begin.length, stop), status: 0 });
        return;
      }
      finish(new Error('root channel closed before the command finished'));
    });
  });
}

/* The shell lane, with the wake knock.
 *
 * The shell lane sleeps like the command lane does: the daemon closes
 * both listeners when the lane goes idle, so a refused connection means
 * "asleep", not "broken" - and the knock on the wake port is what opens
 * it again.  Without this the fallback lane (and every file upload that
 * goes through it) would fail on a sleeping lane. */
async function runCommand(opts, command, timeoutMs, stdinPath) {
  let lastError = null;
  for (let attempt = 0; attempt < 5; attempt++) {
    try {
      return await runCommandOnce(opts, command, timeoutMs, stdinPath);
    } catch (error) {
      if (!isAsleep(error)) throw error;
      lastError = error;
      // The lane is asleep: the knock is what opens it, and the lane
      // needs a moment to bind itself again.
      await knock(opts);
      await delay(1500);
    }
  }
  throw lastError;
}

function parse(buffer, begin, statusMark, end) {
  const from = buffer.indexOf(begin);
  const statusAt = buffer.indexOf(statusMark);
  const to = buffer.indexOf(end);
  let output = '';
  if (from >= 0) {
    const stop = statusAt > from ? statusAt : to;
    output = buffer.slice(from + begin.length, stop);
    // the marker is printed with a trailing newline; that newline belongs to
    // the marker, not to the command's output (it would corrupt a pulled
    // file's checksum)
    if (output.startsWith('\n')) output = output.slice(1);
    if (output.startsWith('\r')) output = output.slice(1);
  }
  let status = 0;
  if (statusAt >= 0) {
    const rest = buffer.slice(statusAt + statusMark.length, to);
    const match = rest.match(/\d+/);
    if (match) status = Number(match[0]);
  }
  return { output, status };
}

/* Write a file to the TV over the shell lane: base64 in chunks, one chunk
 * per command. A 300 KB bundle base64-encodes to ~400 KB, and the shell's
 * line limit refuses that in one piece. */
async function writeRemote(opts, remotePath, data, chunkBytes, mode) {
  const chunk = chunkBytes || 24000;
  const buffer = Buffer.isBuffer(data) ? data : Buffer.from(String(data), 'utf8');
  const encoded = buffer.toString('base64');
  const remote = '/tmp/alvidaa-upload-' + token();
  // One command per chunk: the shell refuses a line that is too long,
  // so the chunks cannot be joined into a single command.  The file is
  // put in place at the end, and the mode is set there too.
  await runCommand(opts, 'rm -f ' + remote + ' ' + remote + '.b64');
  for (let i = 0; i < encoded.length; i += chunk) {
    const piece = encoded.slice(i, i + chunk);
    await runCommand(opts, "printf '%s' '" + piece + "' >> " + remote + '.b64');
  }
  const tail = mode ? ' ; chmod ' + mode + ' ' + remotePath : '';
  await runCommand(opts, 'base64 -d ' + remote + '.b64 > ' + remote + ' ; rm -f ' + remote + '.b64'
    + ' ; mv -f ' + remote + ' ' + remotePath + tail);
  return remotePath;
}

/* Put a command's input on the TV over the shell lane, base64 encoded. */
async function uploadStdin(opts, data) {
  const remote = '/tmp/alvidaa-in-' + token() + '.b64';
  const encoded = Buffer.from(data).toString('base64');
  const chunk = 24000;
  // One command per chunk: the shell refuses a line that is too long.
  await runCommand(opts, 'rm -f ' + remote);
  for (let i = 0; i < encoded.length; i += chunk) {
    await runCommand(opts, "printf '%s' '" + encoded.slice(i, i + chunk) + "' >> " + remote);
  }
  return remote;
}

/* --- the worker: one job, one JSON answer ----------------------------- */

async function workerTask(options) {
  const opts = {
    host: options.host,
    suPort: options.port,
    cmdPort: options.cmdPort,
    wakePort: options.wakePort,
    tokenFile: options.tokenFile
  };
  if (options.write) {
    try {
      const answer = await cmdPush(opts, options.write, options.data, options.mode);
      return { status: 0, output: answer, lane: 'command' };
    } catch (error) {
      // The command lane is not there, or refused the write: the shell
      // lane takes over, where an upload travels as base64 chunks.
      await writeRemote(opts, options.write, options.data, null, options.mode);
      return { status: 0, output: '', lane: 'shell' };
    }
  }
  if (options.pull) {
    try {
      const body = await cmdPull(opts, options.pull);
      return {
        status: 0,
        output: body.toString('utf8'),
        data: body.toString('base64'),
        lane: 'command'
      };
    } catch (error) {
      const result = await runCommand(opts, 'cat ' + options.pull);
      if (result.status !== 0) {
        throw new Error('cannot read ' + options.pull + ' over the root channel (status ' + result.status + ')');
      }
      return {
        status: 0,
        output: result.output,
        data: Buffer.from(result.output, 'utf8').toString('base64'),
        lane: 'shell'
      };
    }
  }
  const command = options.command || '';
  const stdin = options.stdin || null;
  try {
    const result = await cmdExec(opts, command, stdin);
    return {
      status: result.status,
      output: result.body.toString('utf8'),
      lane: 'command'
    };
  } catch (error) {
    const stdinPath = stdin && stdin.length ? await uploadStdin(opts, stdin) : null;
    const result = await runCommand(opts, command, DEFAULT_TIMEOUT_MS, stdinPath);
    return { status: result.status, output: result.output, lane: 'shell' };
  }
}

function worker(argv) {
  const options = {
    host: null,
    port: DEFAULT_SU_PORT,
    cmdPort: DEFAULT_CMD_PORT,
    wakePort: DEFAULT_WAKE_PORT,
    tokenFile: null,
    command: null,
    stdin: null,
    write: null,
    data: null,
    pull: null,
    mode: null
  };
  // The bulky parts travel through files, not through argv: a 1.3 MB
  // candidate base64-encodes to 1.8 MB, and a single argv entry cannot
  // exceed 128 KB (E2BIG).
  for (let i = 0; i < argv.length; i++) {
    const flag = argv[i];
    const value = argv[++i];
    if (flag === '--host') options.host = value;
    else if (flag === '--port') options.port = Number(value);
    else if (flag === '--cmd-port') options.cmdPort = Number(value);
    else if (flag === '--wake-port') options.wakePort = Number(value);
    else if (flag === '--token-file') options.tokenFile = value;
    else if (flag === '--command-file') options.command = fs.readFileSync(value, 'utf8');
    else if (flag === '--stdin-file') options.stdin = fs.readFileSync(value);
    else if (flag === '--write-file') options.write = fs.readFileSync(value, 'utf8');
    else if (flag === '--data-file') options.data = fs.readFileSync(value);
    else if (flag === '--pull-file') options.pull = fs.readFileSync(value, 'utf8');
    else if (flag === '--mode') options.mode = value;
  }
  return workerTask(options);
}

/* --- the host-side API: synchronous, like ssh() was -------------------- */

function call(opts, task) {
  const args = [
    __filename, '--worker',
    '--host', String(opts.host),
    '--port', String(suPort(opts)),
    '--cmd-port', String(cmdPort(opts)),
    '--wake-port', String(wakePort(opts))
  ];
  if (opts.tokenFile) args.push('--token-file', opts.tokenFile);
  // Everything bulky is staged in a file: argv entries are capped at
  // 128 KB each, and a candidate bundle is 1.3 MB.
  const staged = [];
  const stage = (name, buffer) => {
    const file = path.join(os.tmpdir(), 'alvidaa-rc-' + token() + '-' + name);
    fs.writeFileSync(file, buffer);
    staged.push(file);
    return file;
  };
  if (task.command != null) args.push('--command-file', stage('cmd', Buffer.from(task.command, 'utf8')));
  if (task.stdin) args.push('--stdin-file', stage('stdin', task.stdin));
  if (task.write != null) args.push('--write-file', stage('write', Buffer.from(task.write, 'utf8')));
  if (task.data) args.push('--data-file', stage('data', task.data));
  if (task.pull != null) args.push('--pull-file', stage('pull', Buffer.from(task.pull, 'utf8')));
  if (task.mode) args.push('--mode', String(task.mode));
  let result;
  try {
    result = cp.spawnSync(process.execPath, args, {
      encoding: 'utf8', maxBuffer: 64 * 1024 * 1024
    });
  } finally {
    for (const file of staged) {
      try { fs.unlinkSync(file); } catch (_) { /* already gone */ }
    }
  }
  if (result.error) {
    throw new Error('root channel failed: ' + result.error.message);
  }
  if (result.status !== 0) {
    throw new Error('root channel failed on ' + opts.host + ':' + suPort(opts) + ': ' +
      String(result.stderr || '').trim().split('\n').pop());
  }
  let parsed;
  try {
    parsed = JSON.parse(result.stdout);
  } catch (_) {
    throw new Error('root channel returned no answer on ' + opts.host + ':' + suPort(opts));
  }
  return parsed;
}

/* The ssh(opts, command, input) shape the installer expects: the command's
 * output as a string, and a throw when the command failed (ssh reports the
 * exit status the same way). */
function su(opts, command, input) {
  if (opts.dryRun) {
    console.log('[dry-run] root channel ' + opts.host + ' ' + String(command).split('\n')[0]);
    return '';
  }
  const task = { command: String(command) };
  if (input != null && input.length) {
    task.stdin = Buffer.isBuffer(input) ? input : Buffer.from(String(input), 'utf8');
  }
  const result = call(opts, task);
  if (result.status !== 0) {
    throw new Error('command failed (status ' + result.status + '): ' +
      String(command).split('\n')[0] + '\n' +
      String(result.output || '').trim().split('\n').slice(-3).join('\n'));
  }
  return result.output || '';
}

/* Write a file onto the TV. */
function writeFile(opts, remotePath, data) {
  if (opts.dryRun) {
    console.log('[dry-run] root channel write ' + remotePath);
    return '';
  }
  const buffer = Buffer.isBuffer(data) ? data : Buffer.from(String(data), 'utf8');
  call(opts, { write: remotePath, data: buffer });
  return '';
}

/* The deploy-check transport shape: exec, readFile, connect. */
function remote(opts) {
  return {
    exec(command) {
      // The ssh shape: the lane failing throws, a command that failed does
      // not - the caller reads the output.
      const result = call(opts, { command: String(command) });
      return result.output || '';
    },
    readFile(remotePath) {
      const result = call(opts, { pull: remotePath });
      return Buffer.from(result.data || '', 'base64');
    },
    connect(port) {
      return new Promise(resolve => {
        const socket = net.connect({ host: opts.host, port: Number(port) });
        const done = value => {
          try { socket.destroy(); } catch (_) { /* already gone */ }
          resolve(value);
        };
        socket.setTimeout(5000, () => done(false));
        socket.on('connect', () => done(true));
        socket.on('error', () => done(false));
      });
    }
  };
}

module.exports = { su, writeFile, remote, runCommand, framed, DEFAULT_SU_PORT, DEFAULT_CMD_PORT };

if (require.main === module) {
  const argv = process.argv.slice(2);
  if (argv[0] === '--worker') {
    worker(argv.slice(1)).then(result => {
      process.stdout.write(JSON.stringify(result));
    }, error => {
      process.stderr.write(String(error && error.message ? error.message : error) + '\n');
      process.exitCode = 1;
    });
  } else {
    console.log('root-channel.cjs is a transport module; see native-install.cjs --transport su');
  }
}
