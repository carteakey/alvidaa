// The app-owned boot journal runs before any automatic foreground or key request.
const fs = require('fs'), path = require('path');
const bootIdPattern = '[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}';
const kernelBootID = new RegExp('^' + bootIdPattern + '$');
const claimName = new RegExp('^boot-(' + bootIdPattern + ')\\.pending$');

function validBootID(id) {
  if (typeof id !== 'string' || !kernelBootID.test(id)) throw Error('Invalid kernel boot ID');
}

function syncDirectory(base) {
  const fd = fs.openSync(base, 'r');
  try { fs.fsyncSync(fd); } finally { fs.closeSync(fd); }
}

function readBootMarker(marker) {
  try {
    const entry = JSON.parse(fs.readFileSync(marker, 'utf8'));
    if (typeof entry?.bootId !== 'string' || !kernelBootID.test(entry.bootId)) {
      throw Error('Invalid saved boot ID');
    }
    return entry;
  } catch (error) { if (error.code === 'ENOENT') return null; throw error; }
}

function wasReady(entry) {
  return entry?.state === 'ready' && Number.isSafeInteger(entry.readyAt);
}

function previousDecision(marker, bootId) {
  const entry = readBootMarker(marker);
  if (!entry) return 'eligible';
  // Earlier releases recorded an open/ack, without checking for a focused tile.
  if (!wasReady(entry)) return 'stock';
  return entry.bootId === bootId ? 'already-attempted' : 'eligible';
}

function bootClaims(base) {
  return fs.readdirSync(base).filter(name => claimName.test(name));
}

function bootDecision(base, bootId) {
  validBootID(bootId);
  if (bootClaims(base).length) return 'stock';
  const decision = previousDecision(path.join(base, 'boot.json'), bootId);
  if (decision === 'already-attempted') syncDirectory(base);
  return decision;
}

// Keep the exclusive claim until a visible, focused dock is confirmed. A crash
// anywhere before the final rename leaves a veto that also applies to later boots.
async function openOncePerBoot({base, bootId, enabled, ready, open, confirmReady, returnToStock}) {
  if (!enabled()) return 'disabled';
  const decision = bootDecision(base, bootId);
  if (decision !== 'eligible') return decision;
  if (!await ready()) return 'waiting';
  if (!enabled()) return 'disabled';
  if (typeof confirmReady !== 'function' || typeof returnToStock !== 'function') {
    throw Error('Startup requires readiness and stock recovery callbacks');
  }

  const marker = path.join(base, 'boot.json');
  const claim = path.join(base, 'boot-' + bootId + '.pending');
  let fd;
  try { fd = fs.openSync(claim, 'wx', 0o600); }
  catch (error) { if (error.code === 'EEXIST') return 'stock'; throw error; }
  const attemptedAt = Date.now();
  try {
    // A different process may have published readiness while we awaited the bridge.
    const current = previousDecision(marker, bootId);
    if (current !== 'eligible') {
      fs.unlinkSync(claim);
      syncDirectory(base);
      return current;
    }
    fs.writeFileSync(fd, JSON.stringify({bootId, state: 'pending', attemptedAt}) + '\n');
    fs.fsyncSync(fd);
    syncDirectory(base);
    if (!enabled()) return 'disabled';
    try {
      await open();
      if (!enabled()) return 'disabled';
      if (await confirmReady() !== true) throw Error('ArcGlass dock did not acquire focus');
      if (!enabled()) return 'disabled';
      // A partly rewritten claim still vetoes startup regardless of its contents.
      fs.ftruncateSync(fd, 0);
      const bytes = Buffer.from(JSON.stringify({bootId, state: 'ready', attemptedAt, readyAt: Date.now()}) + '\n');
      if (fs.writeSync(fd, bytes, 0, bytes.length, 0) !== bytes.length) throw Error('Incomplete boot record');
      fs.fsyncSync(fd);
      fs.renameSync(claim, marker);
      syncDirectory(base);
      return 'requested';
    } catch (error) {
      if (enabled()) await returnToStock();
      throw error;
    }
  } finally { fs.closeSync(fd); }
}

// An explicit owner action on a later boot. Stopped routing and old kernel IDs
// keep an outstanding confirmation from clearing a new decision. Preserve evidence.
function rearmForNextBoot(base, bootId) {
  validBootID(bootId);
  const config = JSON.parse(fs.readFileSync(path.join(base, 'config.json'), 'utf8'));
  if (config.enabled !== false || config.autostart !== false) throw Error('Disable routing and autostart before rearming');
  const names = bootClaims(base);
  const entry = readBootMarker(path.join(base, 'boot.json'));
  if (names.some(name => name === 'boot-' + bootId + '.pending') || (entry && !wasReady(entry) && entry.bootId === bootId)) {
    throw Error('Rearm from a later stock boot');
  }
  if (entry && !wasReady(entry)) names.push('boot.json');
  if (!names.length) return null;
  const archive = fs.mkdtempSync(path.join(base, 'boot-rearm-'));
  for (const name of names) fs.renameSync(path.join(base, name), path.join(archive, name));
  syncDirectory(archive);
  syncDirectory(base);
  return archive;
}

module.exports = {openOncePerBoot, bootDecision, rearmForNextBoot};
