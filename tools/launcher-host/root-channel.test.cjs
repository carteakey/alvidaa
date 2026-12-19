/* root-channel.test.cjs - the root lane's client, against a fake daemon.
 *
 * Two things are worth a test here, because both are easy to get
 * backwards:
 *
 *   1. the handshake: the daemon asks for the token, the client answers
 *      with the HMAC over the challenge, and the command goes out only
 *      after the daemon has said AUTHOK.
 *   2. the knock: a sleeping lane refuses the connection, and a refused
 *      connection is the one failure a knock can fix - so the client has
 *      to knock, and it has to knock on the *connection* failure, not on
 *      an authentication failure.
 */
'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const dgram = require('node:dgram');
const fs = require('node:fs');
const net = require('node:net');
const os = require('node:os');
const path = require('node:path');
const rc = require('./root-channel.cjs');

const TOKEN = 'a'.repeat(64);

function tokenFile() {
  const file = path.join(os.tmpdir(), 'alvidaa-rc-test-' + process.pid + '-' + Date.now() + '-' + Math.random());
  fs.writeFileSync(file, TOKEN, { mode: 0o600 });
  return file;
}

/* A port nothing listens on: bind one, learn its number, let it go. */
function closedPort() {
  return new Promise(resolve => {
    const server = net.createServer();
    server.listen(0, '127.0.0.1', () => {
      const port = server.address().port;
      server.close(() => resolve(port));
    });
  });
}

function listen(handler) {
  return new Promise(resolve => {
    const server = net.createServer(handler);
    server.listen(0, '127.0.0.1', () => resolve({ server, port: server.address().port }));
  });
}

test('the client answers the challenge and sends the command after AUTHOK', async () => {
  const file = tokenFile();
  const challenge = crypto.randomBytes(16).toString('hex');
  const expected = crypto.createHmac('sha256', Buffer.from(TOKEN, 'hex'))
    .update('vidaa-su-v1 ' + challenge).digest('hex');
  const seen = {};

  const { server, port } = await listen(socket => {
    socket.write('CHALLENGE ' + challenge + '\n');
    let buffer = '';
    socket.on('data', chunk => {
      buffer += chunk.toString('utf8');
      const at = buffer.indexOf('\n');
      if (at < 0) return;
      const line = buffer.slice(0, at).trim();
      buffer = buffer.slice(at + 1);
      if (!seen.auth) {
        assert.equal(line, 'AUTH ' + expected, 'the answer must be the HMAC over the challenge');
        seen.auth = true;
        socket.write('AUTHOK\n');
        return;
      }
      seen.command = line;
      const tok = (line.match(/===BEGIN' '([0-9a-f]+)===/) || [])[1];
      assert.ok(tok, 'the command must carry the markers');
      socket.write('===BEGIN' + tok + '===\nhello from the tv\n===STATUS' + tok + '===\n0\n===END' + tok + '===\n');
      socket.end();
    });
  });

  try {
    const result = await rc.runCommand(
      { host: '127.0.0.1', suPort: port, cmdPort: port, wakePort: 9, tokenFile: file },
      'echo hi');
    assert.equal(result.output, 'hello from the tv\n');
    assert.equal(result.status, 0);
    // The command travels base64-encoded: the shell reads its input
    // line by line, so a command that went out as it is would leave the
    // interactive shell waiting for the rest of the line.
    const encoded = (seen.command.match(/printf '%s' '([A-Za-z0-9+/=]+)'/) || [])[1];
    assert.ok(encoded, 'the command must travel base64-encoded');
    assert.equal(Buffer.from(encoded, 'base64').toString('utf8'), 'echo hi',
      'the daemon must get the command that was asked for');
  } finally {
    server.close();
    fs.unlinkSync(file);
  }
});

test('a command with a newline in it travels in one piece', async () => {
  // The shell reads its input line by line: a command that was sent as
  // it is would leave the interactive shell waiting for the rest of the
  // line - and the answer would never come.  Base64 keeps the command
  // on one line whatever it contains.
  const file = tokenFile();
  const challenge = crypto.randomBytes(16).toString('hex');
  const seen = {};

  const { server, port } = await listen(socket => {
    socket.write('CHALLENGE ' + challenge + '\n');
    let buffer = '';
    socket.on('data', chunk => {
      buffer += chunk.toString('utf8');
      const at = buffer.indexOf('\n');
      if (at < 0) return;
      const line = buffer.slice(0, at).trim();
      buffer = buffer.slice(at + 1);
      if (!seen.auth) {
        seen.auth = true;
        socket.write('AUTHOK\n');
        return;
      }
      seen.command = line;
      const tok = (line.match(/===BEGIN' '([0-9a-f]+)===/) || [])[1];
      assert.ok(tok, 'the command must carry the markers');
      socket.write('===BEGIN' + tok + '===\nok\n===STATUS' + tok + '===\n0\n===END' + tok + '===\n');
      socket.end();
    });
  });

  try {
    const command = 'echo one\necho two';
    const result = await rc.runCommand(
      { host: '127.0.0.1', suPort: port, cmdPort: port, wakePort: 9, tokenFile: file },
      command);
    assert.equal(result.output, 'ok\n');
    assert.ok(!seen.command.includes('\n'), 'the command must travel in one line');
    const encoded = (seen.command.match(/printf '%s' '([A-Za-z0-9+/=]+)'/) || [])[1];
    assert.ok(encoded, 'the command must travel base64-encoded');
    assert.equal(Buffer.from(encoded, 'base64').toString('utf8'), command,
      'the newline must survive the trip');
  } finally {
    server.close();
    fs.unlinkSync(file);
  }
});

test('a sleeping lane is woken with a token knock', async () => {
  const file = tokenFile();
  const knocks = [];
  const nonce = crypto.randomBytes(16).toString('hex');
  const wake = dgram.createSocket('udp4');
  wake.on('message', (message, from) => {
    const text = message.toString('utf8').trim();
    knocks.push(text);
    if (text.startsWith('WAKE-REQ')) {
      // The daemon hands out a challenge of its own.
      wake.send(Buffer.from('WAKE-NONCE ' + nonce + '\n'), from.port, from.address);
      return;
    }
    if (text.startsWith('WAKE ')) {
      wake.send(Buffer.from('WAKE-OK\n'), from.port, from.address);
    }
  });
  await new Promise(resolve => wake.bind(0, '127.0.0.1', resolve));
  const wakePort = wake.address().port;
  const port = await closedPort();

  await assert.rejects(() => rc.runCommand(
    { host: '127.0.0.1', suPort: port, cmdPort: port, wakePort, tokenFile: file },
    'echo hi'));

  assert.ok(knocks.length >= 1, 'a refused connection must be answered with a knock');
  // The knock asks for a challenge first: the answer covers the
  // daemon's own nonce, so it is worth nothing twice and it does not
  // depend on the two clocks agreeing.
  assert.equal(knocks[0].trim(), 'WAKE-REQ');
  const answer = knocks.find(text => text.startsWith('WAKE '));
  assert.ok(answer, 'the challenge must be answered');
  const parts = answer.trim().split(' ');
  assert.equal(parts.length, 3, 'the answer carries no timestamp: ' + answer);
  assert.equal(parts[0], 'WAKE');
  assert.equal(parts[1], nonce, "the answer covers the daemon's challenge");
  // the tag must cover the challenge, or the daemon cannot check it
  const expected = crypto.createHmac('sha256', Buffer.from(TOKEN, 'hex'))
    .update('vidaa-su-wake ' + parts[1]).digest('hex');
  assert.equal(parts[2], expected);
  wake.close();
  fs.unlinkSync(file);
});

test('no token means no knock and a clear error', async () => {
  const port = await closedPort();
  await assert.rejects(
    () => rc.runCommand(
      { host: '127.0.0.1', suPort: port, cmdPort: port, wakePort: 9, tokenFile: '/nonexistent/token' },
      'echo hi'),
    /no token for the root lane/);
});
