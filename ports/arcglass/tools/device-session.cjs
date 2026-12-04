'use strict';
// The owner starts this locally on an already administered Q0721. The receipt
// identifies one session. Only its existing guard handles stop and key restoration.
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const cp = require('node:child_process');
const zlib = require('node:zlib');
const digest = data => crypto.createHash('sha256').update(data).digest('hex');

function binding(ownerDir) {
  if (!/^\/var\/local\/arcglass-auth-[a-f0-9]{16}$/.test(ownerDir) || fs.realpathSync(ownerDir) !== ownerDir) {
    throw Error('Supply the existing private ArcGlass pairing directory');
  }
  const names = ['tokens.json', 'vidaa_cert.pem', 'vidaa_key.pem'];
  const hashes = names.map(name => {
    const fd = fs.openSync(path.join(ownerDir, name), fs.constants.O_RDONLY | fs.constants.O_NOFOLLOW);
    try {
      const st = fs.fstatSync(fd);
      if (!st.isFile() || st.uid !== 65534 || st.nlink !== 1 || (st.mode & 511) !== 0o600 || st.size > 65536) {
        throw Error('Unexpected paired credential file');
      }
      return crypto.createHash('sha256').update(fs.readFileSync(fd)).digest();
    } finally { fs.closeSync(fd); }
  });
  return digest(Buffer.concat(hashes));
}

function run(operation, stage, identity, input) {
  const code = fs.readFileSync(path.join(__dirname, 'launch-device-home.cjs'), 'utf8');
  const result = cp.spawnSync(process.execPath, ['-e', code, '--', operation, stage, identity, 'use'], {
    input, encoding:'utf8', maxBuffer:1024*1024, timeout:30000
  });
  if (result.error) throw result.error;
  if (result.status !== 0) {
    const reason = (result.stderr || '').split('\n').find(line => /^Error: [^\n]{1,120}$/.test(line));
    throw Error(reason || 'The device declined the session request');
  }
  return JSON.parse(result.stdout);
}

async function guardedStart({journal, bootId, start, status, stop, pause, now, timeout = 35000}) {
  const {openOncePerBoot} = require(require('node:fs').existsSync(path.join(__dirname,'service.js')) ? './service.js' : '../native/service.js');
  return openOncePerBoot({
    base:journal, bootId, enabled:() => true, ready:async () => true, open:start,
    confirmReady:async () => {
      const deadline = now() + timeout;
      do {
        const report = await status();
        if (report.result || report.previousBoot) return false;
        if (report.state && report.state.startupReady && report.state.keyArmed &&
            report.state.front === 'arcglass') return true;
        await pause(200);
      } while (now() < deadline);
      return false;
    },
    returnToStock:stop
  });
}

function session(command, receipt, pairing) {
  if (!receipt || !['start', 'status', 'stop'].includes(command) || (command === 'start') !== !!pairing) {
    throw Error('Usage: device-session.cjs start RECEIPT PAIRING_DIRECTORY | status RECEIPT | stop RECEIPT');
  }
  if (process.getuid() !== 0) throw Error('Use the existing owner administrative session on the TV');
  if (command !== 'start') {
    const record = JSON.parse(fs.readFileSync(receipt));
    // A pre-start receipt is sufficient for recovery after an interrupted launch.
    // The bootstrap checks the root-owned stage, device/inode pair and boot ID.
    if (!/^\/var\/local\/arcglass-device-home-[a-f0-9]{24}$/.test(record.stage)) throw Error('Invalid session receipt');
    const st = fs.lstatSync(record.stage);
    if (!st.isDirectory() || st.uid !== 0 || st.isSymbolicLink()) throw Error('Unexpected session directory');
    const identity = record.identity || [st.dev, st.ino].join('-');
    return run(command, record.stage, identity);
  }
  const assets = fs.readFileSync(path.join(__dirname, 'assets.json'));
  const files = {};
  for (const name of ['home-key', 'panel-control', 'device-home-session.cjs']) {
    files[name] = fs.readFileSync(path.join(__dirname, name)).toString('base64');
  }
  for (const [name, entry] of Object.entries(JSON.parse(assets))) {
    if (!/^[\w.-]+(?:\/[\w.-]+)*$/.test(name) || name.split('/').some(v => v === '.' || v === '..')) throw Error('Invalid asset path');
    const value = fs.readFileSync(path.join(__dirname, 'web', name));
    if (value.length !== entry.bytes || digest(value) !== entry.sha) throw Error('Asset differs from manifest');
    files['web/'+name] = value.toString('base64');
  }
  const data = {files, assets:assets.toString('base64'), keys:pairing, pairDigest:binding(pairing)};
  const input = zlib.gzipSync(Buffer.from(JSON.stringify(data)), {level:3});
  const stage = '/var/local/arcglass-device-home-'+crypto.randomBytes(12).toString('hex');
  const fd = fs.openSync(receipt, 'wx', 0o600);
  try {
    fs.writeFileSync(fd, JSON.stringify({stage}) + '\n');
    fs.fsyncSync(fd);
  } finally { fs.closeSync(fd); }
  const started = run('start', stage, digest(input), input);
  const next = receipt + '.' + crypto.randomBytes(6).toString('hex');
  fs.writeFileSync(next, JSON.stringify({stage, identity:started.identity})+'\n', {mode:0o600,flag:'wx'});
  fs.renameSync(next, receipt);
  return started;
}

async function main() {
  const [command, receipt, pairing, journal] = process.argv.slice(2);
  if (command !== 'guarded-start') return session(command, receipt, pairing);
  if (!receipt || !pairing || !journal || process.getuid() !== 0) {
    throw Error('Usage on the TV: device-session.cjs guarded-start RECEIPT PAIRING_DIRECTORY JOURNAL_DIRECTORY');
  }
  const info = fs.lstatSync(journal);
  if (!info.isDirectory() || fs.realpathSync(journal) !== path.resolve(journal) ||
      info.uid !== 0 || (info.mode & 511) !== 0o700) throw Error('Expected an owner-private journal directory');
  const bootId = fs.readFileSync('/proc/sys/kernel/random/boot_id','utf8').trim();
  let attempted = false;
  return guardedStart({journal, bootId,
    start:async () => { session('start', receipt, pairing); attempted = true; return true; },
    status:async () => session('status', receipt),
    stop:async () => { if (attempted) session('stop', receipt); },
    pause:ms => new Promise(resolve => setTimeout(resolve, ms)),
    now:() => Number(process.hrtime.bigint()/1000000n)
  });
}

module.exports = {guardedStart};
if (require.main === module) main().then(result => console.log(JSON.stringify(result))).catch(error => {
  console.error(error.message); process.exitCode = 1;
});
