/* Completed OpenGL frames for a retained view in the same browser. Owns at
 * most one capture/decode in flight. The TV Home consumer can use the same
 * contract with image URLs from a separate, TV-local renderer. */
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory;
  else root.ArcGlassWebGLFrameSource = factory;
}(this, function openFrameSource(renderer, urlAPI, offer, failed) {
  'use strict';
  var active = false, closed = false, busy = false, dirty = false, epoch = 0;
  var connection = renderer.connectFrames(draw, failed);
  if (!connection) return null;
  function available(generation) { return !closed && active && epoch === generation; }
  function complete() {
    busy = false;
    if (!closed && active && dirty) { dirty = false; connection.redraw(); }
  }
  function draw(canvas) {
    if (!active || closed) return;
    if (busy) { dirty = true; return; }
    busy = true;
    var generation = epoch;
    try {
      // Request before the browser discards the default WebGL framebuffer.
      canvas.toBlob(function (blob) {
        if (!available(generation)) { complete(); return; }
        if (!blob) { complete(); failed('Home frame encoding failed'); return; }
        var url;
        try { url = urlAPI.createObjectURL(blob); }
        catch (error) { complete(); failed(error); return; }
        var released = false, consumed = false;
        function done() { if (!consumed) { consumed=true; complete(); } }
        var frame = { url:url, release:function () {
          if (!released) { released = true; urlAPI.revokeObjectURL(url); }
        }};
        try { offer(frame, done); }
        catch (error) { frame.release(); done(); failed(error); }
      }, 'image/png');
    } catch (error) { complete(); failed(error); }
  }
  return {
    present: function (visible) {
      if (closed) return false;
      if (visible !== active) { active = visible; epoch++; dirty = false; }
      return connection.present(visible);
    },
    key: function (value) { return active && !closed && connection.key(value); },
    close: function () {
      if (closed) return;
      closed = true; active = false; dirty = false; epoch++;
      connection.close();
    }
  };
}));
