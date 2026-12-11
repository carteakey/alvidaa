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
const crypto = require('node:crypto');
const cp = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const DEFAULT_SU_PORT = 2323;
const DEFAULT_CMD_PORT = 2324;
const DEFAULT_TIMEOUT_MS = 120000;

function suPort(opts) {
  return Number(opts.suPort) || DEFAULT_SU_PORT;
}

function cmdPort(opts) {
  return Number(opts.cmdPort) || DEFAULT_CMD_PORT;
}

function token() {
  return crypto.randomBytes(6).toString('hex');
}

/* --- the command lane (inside the worker) ------------------------------ */

function connectCmd(opts) {
  return new Promise((resolve, reject) => {
    const socket = net.connect({ host: opts.host, port: cmdPort(opts) });
    socket.setNoDelay(true);
    // A lane that stops talking must not hang the worker for ever: the
    // timeout tears the socket down and the shell lane takes over.
    socket.setTimeout(DEFAULT_TIMEOUT_MS, () => socket.destroy());
    socket.once('connect', () => resolve(socket));
    socket.once('error', reject);
  });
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
  // With input, the command reads it from the decoded payload.
  const body = stdinPath
    ? '{ base64 -d < ' + stdinPath + ' | { ' + command + ' ; } ; }'
    : '{ ' + command + ' ; }';
  return body +
    ' > ' + file + ' 2>&1 ; echo $? > ' + status +
    ' ; ' + begin + ' ; cat ' + file +
    ' ; ' + statusMark + ' ; cat ' + status +
    ' ; ' + end + ' ; rm -f ' + file + ' ' + status;
}

function runCommand(opts, command, timeoutMs, stdinPath) {
  const limit = timeoutMs || DEFAULT_TIMEOUT_MS;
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
      try { socket.destroy(); } catch (_) { /* already gone */ }
      if (error) reject(error); else resolve(value);
    };
    const timer = setTimeout(() => {
      finish(new Error('root channel timed out after ' + limit + 'ms on ' + opts.host + ':' + suPort(opts)));
    }, limit);
    socket.setEncoding('utf8');
    socket.on('connect', () => {
      socket.write(framed(command, tok, stdinPath) + '\n');
    });
    socket.on('data', chunk => {
      buffer += chunk;
      if (buffer.indexOf(end) < 0) return;
      clearTimeout(timer);
      finish(null, parse(buffer, begin, statusMark, end));
    });
    socket.on('error', error => {
      clearTimeout(timer);
      finish(new Error('root channel error on ' + opts.host + ':' + suPort(opts) + ': ' + error.message));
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
function writeRemote(opts, remotePath, data, chunkBytes) {
  const chunk = chunkBytes || 24000;
  const buffer = Buffer.isBuffer(data) ? data : Buffer.from(String(data), 'utf8');
  const encoded = buffer.toString('base64');
  const remote = '/tmp/alvidaa-upload-' + token();
  const steps = [];
  steps.push('rm -f ' + remote + ' ' + remote + '.b64');
  for (let i = 0; i < encoded.length; i += chunk) {
    const piece = encoded.slice(i, i + chunk);
    steps.push("printf '%s' '" + piece + "' >> " + remote + '.b64');
  }
  steps.push('base64 -d ' + remote + '.b64 > ' + remote + ' ; rm -f ' + remote + '.b64');
  steps.push('cat ' + remote + ' > ' + remotePath + ' ; rm -f ' + remote);
  return runCommand(opts, steps.join(' ; '));
}

/* Put a command's input on the TV over the shell lane, base64 encoded. */
function uploadStdin(opts, data) {
  const remote = '/tmp/alvidaa-in-' + token() + '.b64';
  const encoded = Buffer.from(data).toString('base64');
  const chunk = 24000;
  const steps = ['rm -f ' + remote];
  for (let i = 0; i < encoded.length; i += chunk) {
    steps.push("printf '%s' '" + encoded.slice(i, i + chunk) + "' >> " + remote);
  }
  return runCommand(opts, steps.join(' ; ')).then(() => remote);
}

/* --- the worker: one job, one JSON answer ----------------------------- */

async function workerTask(options) {
  const opts = {
    host: options.host,
    suPort: options.port,
    cmdPort: options.cmdPort
  };
  if (options.write) {
    try {
      const answer = await cmdPush(opts, options.write, options.data, options.mode);
      return { status: 0, output: answer, lane: 'command' };
    } catch (error) {
      // The command lane is not there, or refused the write: the shell
      // lane takes over, where an upload travels as base64 chunks.
      await writeRemote(opts, options.write, options.data);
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
    '--cmd-port', String(cmdPort(opts))
  ];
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
