#!/usr/bin/env python3
"""Tier 2 — Lane 3 WebView & Probe Harness.

Serves launcher/ pages (fingerprint-full.html, install-alvidaa-home.html, etc.)
or a pulled operation-ui directory over local HTTP with an auto-injected
profile-driven JS bridge shim:
  - Hisense_* and WebSDK_* getters
  - HiUtils_createRequest (fileRead / fileWrite, open on 09.01/09.09 vs 503 appconfig on 09.50+/09.60+)
  - vowOS / app-service generation-accurate vocabulary
  - Phoenix :9009 mock endpoint (same open vs 503 gate) + /api/recon capture
"""

from __future__ import annotations

import argparse
import json
import mimetypes
import re
import sys
import threading
import urllib.parse
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from tv_profiles import REPO_ROOT, list_profile_ids, load_profile  # noqa: E402

INJECT_TAG = '<script src="/__tv_vm__/bridge-shim.js"></script>'


def build_bridge_shim_js(profile: dict[str, Any], *, phoenix_origin: str = "") -> str:
    """Generate browser JS providing Hisense_*, WebSDK_*, HiUtils_createRequest, and vowOS."""
    cfg = {
        "id": profile["id"],
        "modelName": profile["modelName"],
        "retailModel": profile["retailModel"],
        "firmware": profile["firmware"],
        "chipSet": profile["soc"],
        "brand": profile["brand"],
        "region": profile["region"],
        "countryCode": profile.get("countryCode", profile["region"]),
        "osVersion": profile["osVersion"],
        "panelResolution": profile.get("panelResolution", "3840x2160"),
        "phoenix": profile["phoenix"],
        "appService": profile["appService"],
        "phoenixOrigin": phoenix_origin,
    }
    cfg_json = json.dumps(cfg)
    return f"""(function () {{
  "use strict";
  var CFG = {cfg_json};
  window.__TV_VM_PROFILE__ = CFG;

  window.Hisense_GetFirmWareVersion = function () {{ return CFG.firmware; }};
  window.Hisense_GetChipSetName = function () {{ return CFG.chipSet; }};
  window.Hisense_GetModelName = function () {{ return CFG.modelName; }};
  window.Hisense_GetBrand = function () {{ return CFG.brand; }};
  window.Hisense_GetRegion = function () {{ return CFG.region; }};
  window.Hisense_GetCountryCode = function () {{ return CFG.countryCode; }};
  window.Hisense_GetOSVersion = function () {{ return CFG.osVersion; }};
  window.Hisense_GetPanelResolution = function () {{ return CFG.panelResolution; }};
  window.Hisense_GetTVType = function () {{ return "VIDAA-VM"; }};
  window.Hisense_GetApiVersion = function () {{ return CFG.phoenix.sdkVersion || "1.2.0"; }};
  window.Hisense_GetDeviceInfo = function () {{
    return JSON.stringify({{
      model: CFG.modelName,
      firmware: CFG.firmware,
      chipSet: CFG.chipSet,
      brand: CFG.brand,
      region: CFG.region
    }});
  }};

  if (CFG.appService.generation >= "09.50") {{
    window.WebSDK_GetFirmWareVersion = function () {{ return CFG.firmware; }};
    window.WebSDK_GetChipSetName = function () {{ return CFG.chipSet; }};
    window.WebSDK_GetModelName = function () {{ return CFG.modelName; }};
    window.WebSDK_GetOSVersion = function () {{ return CFG.osVersion; }};
    window.WebSDK_GetCountryCode = function () {{ return CFG.countryCode; }};
    window.WebSDK_GetDeviceInfo = window.Hisense_GetDeviceInfo;
  }}

  window.HiUtils_createRequest = function (action, params) {{
    var xhr = new XMLHttpRequest();
    xhr.open("POST", "/__tv_vm__/bridge/hiutils", false);
    xhr.setRequestHeader("Content-Type", "application/json");
    xhr.send(JSON.stringify({{ action: action, params: params || {{}} }}));
    try {{
      return JSON.parse(xhr.responseText);
    }} catch (e) {{
      return {{ ret: false, code: xhr.status, msg: String(e) }};
    }}
  }};

  window.vowOS = {{
    profile: CFG.id,
    generation: CFG.appService.generation,
    appService: {{
      call: function (method, params) {{
        var xhr = new XMLHttpRequest();
        xhr.open("POST", "/__tv_vm__/bridge/app-service", false);
        xhr.setRequestHeader("Content-Type", "application/json");
        xhr.send(JSON.stringify({{ method: method, params: params || {{}} }}));
        return JSON.parse(xhr.responseText);
      }}
    }}
  }};
}})();
"""


def inject_shim_into_html(html: str) -> str:
    if INJECT_TAG in html:
        return html
    head_re = re.compile(r"(<head[^>]*>)", re.IGNORECASE)
    if head_re.search(html):
        return head_re.sub(r"\1\n" + INJECT_TAG, html, count=1)
    return INJECT_TAG + "\n" + html


class Lane3HarnessState:
    def __init__(
        self,
        profile: dict[str, Any],
        *,
        serve_dir: Path,
        virtual_fs_root: Path | None = None,
    ) -> None:
        self.profile = profile
        self.serve_dir = serve_dir.resolve()
        self.virtual_fs_root = virtual_fs_root.resolve() if virtual_fs_root else None
        self.recon_reports: list[dict[str, Any]] = []
        self.virtual_files: dict[str, str] = {
            "websdk/Appinfo.json": json.dumps({"AppInfo": []}),
        }
        self._lock = threading.RLock()

    def handle_hiutils(self, action: str, params: dict[str, Any]) -> tuple[int, dict[str, Any]]:
        with self._lock:
            ph = self.profile["phoenix"]
            gated = ph.get("fileWriteGate") == "gated-503"
            if action == "fileWrite":
                if gated:
                    return HTTPStatus.SERVICE_UNAVAILABLE, {
                        "ret": False,
                        "code": 503,
                        "msg": ph.get(
                            "gateMessage",
                            "client request permission check error, please check appconfig",
                        ),
                    }
                rel = str(params.get("path", "")).lstrip("/")
                data = str(params.get("writedata", ""))
                self.virtual_files[rel] = data
                return HTTPStatus.OK, {"ret": True, "code": 200, "path": rel, "bytes": len(data)}
            if action == "fileRead":
                rel = str(params.get("path", "")).lstrip("/")
                if rel in self.virtual_files:
                    return HTTPStatus.OK, {"ret": True, "code": 200, "data": self.virtual_files[rel]}
                if self.virtual_fs_root is not None:
                    cand = (self.virtual_fs_root / "APPS" / rel).resolve()
                    try:
                        cand.relative_to(self.virtual_fs_root)
                        if cand.is_file():
                            return HTTPStatus.OK, {
                                "ret": True,
                                "code": 200,
                                "data": cand.read_text(encoding="utf-8", errors="replace"),
                            }
                    except ValueError:
                        pass
                return HTTPStatus.NOT_FOUND, {"ret": False, "code": 404, "msg": f"ENOENT: /APPS/{rel}"}
            return HTTPStatus.BAD_REQUEST, {"ret": False, "code": 400, "msg": f"unknown action: {action}"}

    def handle_phoenix_root(self) -> tuple[int, dict[str, Any]]:
        ph = self.profile["phoenix"]
        if ph.get("fileWriteGate") == "gated-503":
            return HTTPStatus.SERVICE_UNAVAILABLE, {
                "ret": False,
                "code": 503,
                "msg": ph.get("gateMessage", "client request permission check error, please check appconfig"),
                "sdkVersion": ph.get("sdkVersion", "1.5.0"),
            }
        return HTTPStatus.OK, {
            "ret": True,
            "code": 200,
            "service": "phoenix",
            "sdkVersion": ph.get("sdkVersion", "1.2.0"),
        }

    def handle_app_service(self, method: str, params: dict[str, Any]) -> tuple[int, dict[str, Any]]:
        svc = self.profile["appService"]
        if method not in set(svc.get("supportedMethods", [])):
            return HTTPStatus.NOT_FOUND, {
                "ok": False,
                "method": method,
                "error": f"unsupported method on {self.profile['id']} ({svc['generation']})",
            }
        if method in ("getCurrentShowApps", "getAppList"):
            return HTTPStatus.OK, {"ok": True, "method": method, "apps": svc.get("apps", [])}
        return HTTPStatus.OK, {"ok": True, "method": method, "params": params}


def make_lane3_handler(state: Lane3HarnessState) -> type[BaseHTTPRequestHandler]:
    class Lane3Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt: str, *args: Any) -> None:
            return

        def _send_bytes(self, status: int, data: bytes, content_type: str) -> None:
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def _send_json(self, status: int, body: dict[str, Any]) -> None:
            self._send_bytes(status, json.dumps(body, indent=2).encode("utf-8"), "application/json; charset=utf-8")

        def _read_json(self) -> dict[str, Any]:
            length = int(self.headers.get("Content-Length", "0") or "0")
            raw = self.rfile.read(length) if length > 0 else b"{}"
            return json.loads(raw.decode("utf-8") or "{}")

        def do_OPTIONS(self) -> None:
            self.send_response(HTTPStatus.NO_CONTENT)
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
            self.send_header("Access-Control-Allow-Headers", "Content-Type")
            self.end_headers()

        def do_GET(self) -> None:
            parsed = urllib.parse.urlparse(self.path)
            path = parsed.path

            if path == "/__tv_vm__/bridge-shim.js":
                js = build_bridge_shim_js(state.profile).encode("utf-8")
                self._send_bytes(HTTPStatus.OK, js, "application/javascript; charset=utf-8")
                return
            if path == "/__tv_vm__/profile":
                self._send_json(HTTPStatus.OK, state.profile)
                return
            if path == "/__tv_vm__/recon":
                self._send_json(HTTPStatus.OK, {"count": len(state.recon_reports), "reports": state.recon_reports})
                return
            if path in ("/__tv_vm__/phoenix/", "/__tv_vm__/phoenix"):
                status, body = state.handle_phoenix_root()
                self._send_json(status, body)
                return

            rel = path.lstrip("/") or "fingerprint-full.html"
            target = (state.serve_dir / rel).resolve()
            try:
                target.relative_to(state.serve_dir)
            except ValueError:
                self._send_json(HTTPStatus.FORBIDDEN, {"ok": False, "error": "path traversal refused"})
                return
            if target.is_dir():
                target = target / "index.html"
            if not target.is_file():
                self._send_json(HTTPStatus.NOT_FOUND, {"ok": False, "error": f"not found: {rel}"})
                return

            ctype, _ = mimetypes.guess_type(str(target))
            ctype = ctype or "application/octet-stream"
            if target.suffix.lower() in (".html", ".htm"):
                html = inject_shim_into_html(target.read_text(encoding="utf-8", errors="replace"))
                self._send_bytes(HTTPStatus.OK, html.encode("utf-8"), "text/html; charset=utf-8")
            else:
                self._send_bytes(HTTPStatus.OK, target.read_bytes(), ctype)

        def do_POST(self) -> None:
            parsed = urllib.parse.urlparse(self.path)
            try:
                body = self._read_json()
            except ValueError as exc:
                self._send_json(HTTPStatus.BAD_REQUEST, {"ok": False, "error": f"invalid JSON: {exc}"})
                return

            if parsed.path == "/api/recon":
                with state._lock:
                    state.recon_reports.append(body)
                self._send_json(HTTPStatus.OK, {"ok": True, "stored": len(state.recon_reports)})
                return
            if parsed.path == "/__tv_vm__/bridge/hiutils":
                status, resp = state.handle_hiutils(str(body.get("action", "")), body.get("params") or {})
                self._send_json(status, resp)
                return
            if parsed.path == "/__tv_vm__/bridge/app-service":
                status, resp = state.handle_app_service(str(body.get("method", "")), body.get("params") or {})
                self._send_json(status, resp)
                return
            if parsed.path == "/__tv_vm__/phoenix/fileWrite":
                status, resp = state.handle_hiutils("fileWrite", body)
                self._send_json(status, resp)
                return
            if parsed.path == "/__tv_vm__/phoenix/fileRead":
                status, resp = state.handle_hiutils("fileRead", body)
                self._send_json(status, resp)
                return
            self._send_json(HTTPStatus.NOT_FOUND, {"ok": False, "error": f"unknown POST path: {parsed.path}"})

    return Lane3Handler


def start_lane3_harness(
    profile_name_or_path: str | Path,
    *,
    serve_dir: Path | None = None,
    virtual_fs_root: Path | None = None,
    host: str = "127.0.0.1",
    port: int = 0,
) -> tuple[ThreadingHTTPServer, Lane3HarnessState, threading.Thread]:
    profile = load_profile(profile_name_or_path)
    root_dir = serve_dir if serve_dir is not None else (REPO_ROOT / "launcher")
    state = Lane3HarnessState(profile, serve_dir=root_dir, virtual_fs_root=virtual_fs_root)
    server = ThreadingHTTPServer((host, port), make_lane3_handler(state))
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    return server, state, thread


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Tier 2 Lane 3 WebView & Probe Harness.")
    parser.add_argument(
        "--profile",
        default="50A51HUV",
        help=f"Model profile id or JSON path (built-in: {', '.join(list_profile_ids())})",
    )
    parser.add_argument(
        "--serve-dir",
        type=Path,
        default=REPO_ROOT / "launcher",
        help="Directory to serve (default: launcher/; can point to a pulled operation-ui bundle)",
    )
    parser.add_argument(
        "--rootfs",
        type=Path,
        default=None,
        help="Optional synthetic or pulled rootfs for virtual fileRead lookups",
    )
    parser.add_argument("--host", default="127.0.0.1", help="Bind host (default: 127.0.0.1)")
    parser.add_argument("--port", type=int, default=8771, help="Bind port (default: 8771)")
    args = parser.parse_args(argv)

    profile = load_profile(args.profile)
    state = Lane3HarnessState(profile, serve_dir=args.serve_dir, virtual_fs_root=args.rootfs)
    server = ThreadingHTTPServer((args.host, args.port), make_lane3_handler(state))
    actual_port = server.server_address[1]
    print(
        f"[lane3_harness] Serving {args.serve_dir} with profile {profile['id']} ({profile['firmware']}) "
        f"on http://{args.host}:{actual_port}"
    )
    print(
        f"  Phoenix gate: {profile['phoenix']['fileWriteGate']} | "
        f"Try: http://{args.host}:{actual_port}/fingerprint-full.html"
    )
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
