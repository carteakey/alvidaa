// Conservative admission policy for a bounded native Home experiment.
// No I/O, timers, input ownership, app launching or automatic app-exit inference.
// RemoteNow receipt freshness is not proof of platform focus/panel presentation.
const monotonicMs = () => Number(process.hrtime.bigint() / 1000000n);

class TrialHomePolicy {
  constructor({now = monotonicMs, timeoutMs = 1500, maxStateAgeMs = 250} = {}) {
    if (typeof now !== 'function' || !Number.isFinite(timeoutMs) || timeoutMs <= 0 || timeoutMs > 1500 ||
        !Number.isFinite(maxStateAgeMs) || maxStateAgeMs < 0 || maxStateAgeMs > 250) {
      throw new RangeError('Bounded monotonic Home policy options required');
    }
    this.now = now;
    this.timeoutMs = timeoutMs;
    this.maxStateAgeMs = maxStateAgeMs;
    this.generation = 0;
    this.pending = null;
    this.admitted = null;
  }

  clock() {
    const value = this.now();
    if (!Number.isFinite(value) || value < 0) throw new RangeError('Invalid monotonic clock');
    return value;
  }

  expire(now = this.clock()) {
    if (this.pending && now >= this.pending.deadline) this.pending = null;
  }

  // Return an opaque generation, including when a delayed receipt is already
  // expired. isCurrent() is the authority for continuing asynchronous work.
  home(atMs) {
    this.yield();
    const now = this.clock();
    if (!Number.isFinite(atMs) || atMs < 0 || atMs > now) {
      throw new RangeError('HOME receipt must use the current monotonic timebase');
    }
    if (now < atMs + this.timeoutMs) {
      this.pending = {generation: this.generation, inputAtMs: atMs, deadline: atMs + this.timeoutMs};
    }
    return this.generation;
  }

  // A new explicit HOME is necessary. Neither hello/snapshot nor a cached
  // remote_launcher state can start a trial, and admission happens only once.
  onState(state, receivedMs = this.clock()) {
    const now = this.clock();
    this.expire(now);
    if (!state || state.t !== 'tvstate') return null;
    if (state.connected !== true || state.stateCurrentConnection !== true) {
      this.disconnect();
      return null;
    }
    const pending = this.pending;
    if (!pending || state.state !== 'remote_launcher' || state.stateKnown !== true ||
        !Number.isFinite(receivedMs) || receivedMs > now ||
        now - receivedMs > this.maxStateAgeMs || !Number.isFinite(state.stateAgeMs) ||
        state.stateAgeMs < 0 || state.stateAgeMs + now - receivedMs > this.maxStateAgeMs) return null;
    // The bridge can deliver an already-aged snapshot after the button press.
    // Even its latest possible event time must be later than the HOME intent.
    if (receivedMs - state.stateAgeMs <= pending.inputAtMs) return null;
    this.pending = null;
    this.admitted = pending;
    return {action: 'show', generation: pending.generation, inputAtMs: pending.inputAtMs};
  }

  // Call synchronously on native key yield, launch/source intent or connection
  // loss, before queued async show work. The owner still must hide/disarm.
  yield() {
    this.generation++;
    this.pending = null;
    this.admitted = null;
  }

  intent() { this.yield(); }
  disconnect() { this.yield(); }

  isCurrent(generation) {
    this.expire();
    return generation === this.generation &&
      (this.pending?.generation === generation || this.admitted?.generation === generation);
  }

  // Finishing an old show cannot invalidate a newer physical HOME request.
  // Admitted work has no implicit timer: the caller owns its finite show timeout.
  finish(generation) {
    if (!this.isCurrent(generation)) return false;
    this.pending = null;
    this.admitted = null;
    return true;
  }
}

module.exports = {TrialHomePolicy};
