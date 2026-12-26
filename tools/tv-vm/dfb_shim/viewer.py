#!/usr/bin/env python3
"""Tier 2 — Tiny local HTTP viewer and remote-key injector for dfb_shim."""

from __future__ import annotations

import argparse
import json
import threading
import urllib.parse
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any

VIEWER_HTML = """<!doctype html>
<html>
<head>
<meta charset="utf-8">
<title>Alvidaa DirectFB Shim Viewer</title>
<style>
  body { margin: 0; background: #10151e; color: #e2e8f0; font: 14px/1.4 system-ui, sans-serif; display: flex; flex-direction: column; align-items: center; padding: 16px; }
  img { max-width: 92vw; max-height: 75vh; border: 1px solid #334155; background: #000; }
  .keys { margin-top: 12px; display: flex; flex-wrap: wrap; gap: 8px; }
  button { background: #1e293b; color: #f8fafc; border: 1px solid #475569; border-radius: 6px; padding: 8px 14px; cursor: pointer; }
  button:hover { background: #334155; }
</style>
</head>
<body>
  <h3>Alvidaa DirectFB Shim Viewer (1920x1080)</h3>
  <img id="fb" src="/frame.bmp" alt="DirectFB framebuffer" />
  <div class="keys">
    <button onclick="sendKey('up')">Up</button>
    <button onclick="sendKey('down')">Down</button>
    <button onclick="sendKey('left')">Left</button>
    <button onclick="sendKey('right')">Right</button>
    <button onclick="sendKey('ok')">OK</button>
    <button onclick="sendKey('back')">Back</button>
    <button onclick="sendKey('home')">Home</button>
    <button onclick="sendKey('menu')">Menu</button>
    <button onclick="sendKey('exit')">Exit</button>
  </div>
<script>
  function sendKey(key) {
    fetch('/key', { method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify({ key: key, action: 'tap' }) });
  }
  document.addEventListener('keydown', function (ev) {
    var map = { ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: 'left', ArrowRight: 'right', Enter: 'ok', Backspace: 'back', Escape: 'exit', Home: 'home' };
    if (map[ev.key]) { ev.preventDefault(); sendKey(map[ev.key]); }
  });
  setInterval(function () {
    document.getElementById('fb').src = '/frame.bmp?t=' + Date.now();
  }, 500);
</script>
</body>
</html>
"""

ALLOWED_KEYS = {
    "up", "down", "left", "right", "ok", "select", "enter",
    "back", "escape", "exit", "home", "menu",
    "volume_up", "volume_down", "mute", "source", "setup",
    "close", "lostfocus", "destroyed",
}
ALLOWED_ACTIONS = {"tap", "press", "release"}


class DfbViewerState:
    def __init__(self, bmp_path: Path, key_file: Path) -> None:
        self.bmp_path = bmp_path
        self.key_file = key_file
        self.injected_count = 0
        self._lock = threading.RLock()

    def inject_key(self, key: str, action: str = "tap") -> dict[str, Any]:
        key_l = key.strip().lower()
        act_l = action.strip().lower()
        if key_l not in ALLOWED_KEYS:
            raise ValueError(f"unsupported key: {key!r}")
        if act_l not in ALLOWED_ACTIONS:
            raise ValueError(f"unsupported action: {action!r}")
        line = key_l if key_l in ("close", "lostfocus", "destroyed") else f"{act_l} {key_l}"
        with self._lock:
            self.key_file.parent.mkdir(parents=True, exist_ok=True)
            with self.key_file.open("a", encoding="utf-8") as fh:
                fh.write(line + "\n")
            self.injected_count += 1
            return {"ok": True, "line": line, "injectedCount": self.injected_count}

    def status(self) -> dict[str, Any]:
        exists = self.bmp_path.is_file()
        size = self.bmp_path.stat().st_size if exists else 0
        return {
            "ok": True,
            "bmpPath": str(self.bmp_path),
            "bmpExists": exists,
            "bmpBytes": size,
            "keyFile": str(self.key_file),
            "injectedCount": self.injected_count,
        }


def make_viewer_handler(state: DfbViewerState) -> type[BaseHTTPRequestHandler]:
    class ViewerHandler(BaseHTTPRequestHandler):
        def log_message(self, fmt: str, *args: Any) -> None:
            return

        def _send(self, status: int, body: bytes, ctype: str) -> None:
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass

        def do_GET(self) -> None:
            path = urllib.parse.urlparse(self.path).path
            if path == "/":
                self._send(HTTPStatus.OK, VIEWER_HTML.encode("utf-8"), "text/html; charset=utf-8")
                return
            if path == "/status":
                self._send(HTTPStatus.OK, json.dumps(state.status()).encode("utf-8"), "application/json")
                return
            if path == "/frame.bmp":
                if not state.bmp_path.is_file():
                    self._send(HTTPStatus.NOT_FOUND, b"no frame captured yet", "text/plain")
                    return
                self._send(HTTPStatus.OK, state.bmp_path.read_bytes(), "image/bmp")
                return
            self._send(HTTPStatus.NOT_FOUND, b"not found", "text/plain")

        def do_POST(self) -> None:
            path = urllib.parse.urlparse(self.path).path
            if path != "/key":
                self._send(HTTPStatus.NOT_FOUND, b"not found", "text/plain")
                return
            length = int(self.headers.get("Content-Length", "0") or "0")
            raw = self.rfile.read(length) if length > 0 else b"{}"
            try:
                body = json.loads(raw.decode("utf-8") or "{}")
                res = state.inject_key(str(body.get("key", "")), str(body.get("action", "tap")))
                self._send(HTTPStatus.OK, json.dumps(res).encode("utf-8"), "application/json")
            except (ValueError, KeyError) as exc:
                err = json.dumps({"ok": False, "error": str(exc)}).encode("utf-8")
                self._send(HTTPStatus.BAD_REQUEST, err, "application/json")

    return ViewerHandler


def start_viewer(
    bmp_path: Path,
    key_file: Path,
    *,
    host: str = "127.0.0.1",
    port: int = 0,
) -> tuple[ThreadingHTTPServer, DfbViewerState, threading.Thread]:
    state = DfbViewerState(bmp_path, key_file)
    server = ThreadingHTTPServer((host, port), make_viewer_handler(state))
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    return server, state, thread


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="DirectFB Shim HTTP framebuffer viewer & key injector.")
    parser.add_argument("--bmp", type=Path, default=Path("/tmp/alvidaa-dfb-frame.bmp"))
    parser.add_argument("--key-file", type=Path, default=Path("/tmp/alvidaa-dfb-keys.txt"))
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8780)
    args = parser.parse_args(argv)

    state = DfbViewerState(args.bmp, args.key_file)
    server = ThreadingHTTPServer((args.host, args.port), make_viewer_handler(state))
    print(f"[dfb_shim viewer] http://{args.host}:{server.server_address[1]} (bmp={args.bmp}, keys={args.key_file})")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
