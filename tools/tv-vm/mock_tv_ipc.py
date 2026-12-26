#!/usr/bin/env python3
"""Tier 2 — Replayable Mock Vendor IPC Daemon for VIDAA TV model profiles.

Simulates:
  - Model-RPC (kilby.sl2.*) get / set / invoke
  - APM app-status, launch admission (including 70A6K BRA Ginga ginga=started),
    and Home return lifecycle events
  - App-service vocabulary enforcement (09.01/09.09 vs 09.50/09.62)
  - Optional Phoenix :9009 HTTP responses (open vs 503 appconfig gate)
  - Optional SSDP /dd.xml UPnP descriptor
  - JSONL trace recording and deterministic replay
"""

from __future__ import annotations

import argparse
import copy
import datetime as _dt
import json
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

from tv_profiles import list_profile_ids, load_profile  # noqa: E402

# Built-in fallback idle holders mirrored from supervisor/broker.hpp
BUILTIN_IDLE_APPS = {
    "ai_manager",
    "AirPlayDaemon",
    "AirPlayBridge",
    "AirPlayApp",
    "phoenix",
    "remoteapp_biz_client",
}


class MockTvIpcState:
    """Thread-safe in-memory state machine for a single virtual TV model."""

    def __init__(self, profile: dict[str, Any], *, record_path: Path | None = None) -> None:
        self.profile = copy.deepcopy(profile)
        self.record_path = record_path
        self._lock = threading.RLock()
        self.reset()

    def reset(self) -> None:
        with self._lock:
            self.rpc: dict[str, Any] = copy.deepcopy(self.profile.get("modelRpc", {}))
            apm = self.profile.get("apm", {})
            init = apm.get("initialAppStatus", {"appId": "browser", "status": "background"})
            self.status_app_id: str = str(init["appId"])
            self.app_status: str = str(init["status"])
            self.app_statuses: dict[str, str] = copy.deepcopy(
                apm.get("initialAppStatuses", {self.status_app_id: self.app_status})
            )
            self.resident_idle: list[str] = list(apm.get("residentIdleStatus", []))
            self.source_name: str = str(apm.get("initialSourceName", "None"))
            self.active_app: str | None = None
            self.events: list[dict[str, Any]] = []
            self.virtual_files: dict[str, str] = {}

    def _record(self, event_type: str, payload: dict[str, Any]) -> dict[str, Any]:
        entry = {
            "at": _dt.datetime.now(_dt.timezone.utc).isoformat().replace("+00:00", "Z"),
            "model": self.profile["id"],
            "type": event_type,
            "payload": payload,
        }
        self.events.append(entry)
        if self.record_path is not None:
            self.record_path.parent.mkdir(parents=True, exist_ok=True)
            with self.record_path.open("a", encoding="utf-8") as fh:
                fh.write(json.dumps(entry) + "\n")
        return entry

    def is_source_free(self) -> bool:
        return self.source_name in ("", "None", "none", "LAUNCHER")

    def is_idle_status(self, extra_allowed: list[str] | None = None) -> bool:
        pair = f"{self.status_app_id}:{self.app_status}"
        if self.app_status in ("stopped", "registered", "launcher"):
            return True
        allowed_pairs = set(self.resident_idle)
        if extra_allowed:
            allowed_pairs.update(extra_allowed)
        if pair in allowed_pairs:
            return True
        if self.status_app_id in BUILTIN_IDLE_APPS and self.app_status in ("background", "paused", "stopped"):
            return True
        return False

    def apm_status_snapshot(self, extra_allowed: list[str] | None = None) -> dict[str, Any]:
        with self._lock:
            return {
                "model": self.profile["id"],
                "firmware": self.profile["firmware"],
                "procName": self.profile["uiStack"]["procName"],
                "ipcQueue": self.profile["uiStack"]["ipcQueue"],
                "modelRpc": self.profile["uiStack"]["modelRpc"],
                "restoreStrategy": self.profile["uiStack"]["restoreStrategy"],
                "selinuxMode": self.profile["security"]["selinuxMode"],
                "sourceName": self.source_name,
                "sourceFree": self.is_source_free(),
                "statusAppId": self.status_app_id,
                "appStatus": self.app_status,
                "appStatuses": dict(self.app_statuses),
                "idleWhitelist": list(self.resident_idle),
                "idleStatus": self.is_idle_status(extra_allowed),
                "activeApp": self.active_app,
            }

    def set_app_status(self, app_id: str, status: str, *, set_slot: bool = True) -> dict[str, Any]:
        with self._lock:
            self.app_statuses[app_id] = status
            if set_slot:
                self.status_app_id = app_id
                self.app_status = status
            self._record("apm.app_status", {"appId": app_id, "status": status, "setSlot": set_slot})
            return self.apm_status_snapshot()

    def launch_app(
        self,
        app_id: str,
        *,
        route: str = "1",
        allow_idle_statuses: list[str] | None = None,
    ) -> tuple[int, dict[str, Any]]:
        with self._lock:
            source_free = self.is_source_free()
            idle_ok = self.is_idle_status(allow_idle_statuses)
            if not source_free or not idle_ok:
                reason = (
                    f"source busy: {self.source_name}"
                    if not source_free
                    else f"unknown app-status holder: {self.status_app_id}={self.app_status}"
                )
                refusal = {
                    "ok": False,
                    "stage": "native-launch-refused",
                    "route": route,
                    "appId": app_id,
                    "sourceName": self.source_name,
                    "sourceFree": source_free,
                    "idleStatus": idle_ok,
                    "statusAppId": self.status_app_id,
                    "appStatus": self.app_status,
                    "appStatuses": ",".join(f"{k}={v}" for k, v in sorted(self.app_statuses.items())),
                    "reason": reason,
                }
                self._record("apm.launch_refused", refusal)
                return HTTPStatus.CONFLICT, refusal

            self.active_app = app_id
            self.status_app_id = app_id
            self.app_status = "started"
            self.app_statuses[app_id] = "started"
            result = {
                "ok": True,
                "stage": "native-launch-ok",
                "route": route,
                "appId": app_id,
                "activeApp": app_id,
                "sourceFree": True,
                "idleStatus": True,
            }
            self._record("apm.launch_ok", result)
            return HTTPStatus.OK, result

    def return_home(self) -> dict[str, Any]:
        with self._lock:
            prev = self.active_app
            if prev:
                self.app_statuses[prev] = "stopped"
            self.active_app = None
            init = self.profile["apm"]["initialAppStatus"]
            self.status_app_id = str(init["appId"])
            # Preserve modified status if operator explicitly stopped a resident app (e.g. ginga)
            self.app_status = self.app_statuses.get(self.status_app_id, str(init["status"]))
            self.source_name = "None"
            self.rpc["kilby.sl2.vstr.source.input.name"] = "None"
            res = {
                "ok": True,
                "stage": "apm-return-home",
                "previousApp": prev,
                "statusAppId": self.status_app_id,
                "appStatus": self.app_status,
            }
            self._record("apm.return", res)
            return res

    def rpc_get(self, key: str) -> tuple[int, dict[str, Any]]:
        with self._lock:
            if key not in self.rpc:
                return HTTPStatus.NOT_FOUND, {"ok": False, "key": key, "error": "unknown key"}
            return HTTPStatus.OK, {"ok": True, "key": key, "value": self.rpc[key]}

    def rpc_set(self, key: str, value: Any) -> dict[str, Any]:
        with self._lock:
            self.rpc[key] = value
            if key == "kilby.sl2.vstr.source.input.name":
                self.source_name = str(value)
            self._record("rpc.set", {"key": key, "value": value})
            return {"ok": True, "key": key, "value": value}

    def rpc_invoke(self, action: str, args: list[Any]) -> dict[str, Any]:
        with self._lock:
            out: dict[str, Any] = {"ok": True, "action": action, "args": args}
            if action == "kilby.sl2.action.source.switch" and len(args) >= 3:
                out["dispatched"] = "source.switch"
            self._record("rpc.invoke", out)
            return out

    def app_service_call(self, method: str, params: dict[str, Any] | None = None) -> tuple[int, dict[str, Any]]:
        with self._lock:
            svc = self.profile["appService"]
            supported = set(svc.get("supportedMethods", []))
            if method not in supported:
                err = {
                    "ok": False,
                    "method": method,
                    "generation": svc["generation"],
                    "error": f"unsupported app-service method on {self.profile['id']} ({self.profile['firmware']}): {method}",
                    "supportedMethods": sorted(supported),
                }
                self._record("app_service.unsupported", err)
                return HTTPStatus.NOT_FOUND, err

            params = params or {}
            if method in ("getCurrentShowApps", "getAppList"):
                resp = {"ok": True, "method": method, "apps": svc.get("apps", [])}
            elif method in ("getAppInfo", "getAppInfoByAppId"):
                wanted = params.get("appId")
                found = next((a for a in svc.get("apps", []) if a["appId"] == wanted), None)
                resp = {"ok": True, "method": method, "app": found}
            elif method in ("removeApp", "removeOneAppByLauncher"):
                resp = {"ok": True, "method": method, "removed": params.get("appId")}
            else:
                resp = {"ok": True, "method": method, "params": params}
            self._record("app_service.call", {"method": method, "params": params})
            return HTTPStatus.OK, resp

    def phoenix_request(self, action: str, payload: dict[str, Any] | None = None) -> tuple[int, dict[str, Any]]:
        with self._lock:
            ph = self.profile["phoenix"]
            gated = ph.get("fileWriteGate") == "gated-503"
            if action == "root":
                if gated:
                    return HTTPStatus.SERVICE_UNAVAILABLE, {
                        "ret": False,
                        "code": 503,
                        "msg": ph.get("gateMessage", "client request permission check error, please check appconfig"),
                        "sdkVersion": ph.get("sdkVersion", "1.5.0"),
                    }
                return HTTPStatus.OK, {
                    "ret": True,
                    "code": 200,
                    "service": "phoenix-mock",
                    "sdkVersion": ph.get("sdkVersion", "1.2.0"),
                }
            if action == "fileWrite":
                if gated:
                    return HTTPStatus.SERVICE_UNAVAILABLE, {
                        "ret": False,
                        "code": 503,
                        "msg": ph.get("gateMessage", "client request permission check error, please check appconfig"),
                    }
                path = str((payload or {}).get("path", ""))
                data = str((payload or {}).get("writedata", ""))
                self.virtual_files[path] = data
                self._record("phoenix.fileWrite", {"path": path, "bytes": len(data)})
                return HTTPStatus.OK, {"ret": True, "code": 200, "path": path, "bytes": len(data)}
            if action == "fileRead":
                path = str((payload or {}).get("path", ""))
                if path in self.virtual_files:
                    return HTTPStatus.OK, {"ret": True, "code": 200, "data": self.virtual_files[path]}
                return HTTPStatus.NOT_FOUND, {"ret": False, "code": 404, "msg": f"ENOENT: /APPS/{path}"}
            return HTTPStatus.NOT_FOUND, {"ret": False, "code": 404, "msg": f"unknown phoenix action: {action}"}

    def ssdp_xml(self) -> str:
        ssdp = self.profile.get("ssdp", {})
        tp = ssdp.get("transportProtocol", "")
        tp_tag = f"\n    <transport_protocol>{tp}</transport_protocol>" if tp else ""
        return (
            '<?xml version="1.0" encoding="utf-8"?>\n'
            '<root xmlns="urn:schemas-upnp-org:device-1-0">\n'
            "  <device>\n"
            f"    <deviceType>{ssdp.get('deviceType', 'urn:schemas-upnp-org:device:MediaRenderer:1')}</deviceType>\n"
            f"    <friendlyName>{self.profile.get('friendlyName', self.profile['id'])}</friendlyName>\n"
            f"    <manufacturer>{'Toshiba' if self.profile['brand'] == 'tos' else 'Hisense'}</manufacturer>\n"
            f"    <modelName>{self.profile['modelName']}</modelName>\n"
            f"    <modelNumber>{self.profile['firmware']}</modelNumber>{tp_tag}\n"
            "  </device>\n"
            "</root>\n"
        )

    def replay_trace(self, trace_path: Path) -> list[dict[str, Any]]:
        results: list[dict[str, Any]] = []
        for raw in trace_path.read_text(encoding="utf-8").splitlines():
            line = raw.strip()
            if not line:
                continue
            ev = json.loads(line)
            etype = ev.get("type")
            p = ev.get("payload", {})
            if etype == "rpc.set":
                results.append(self.rpc_set(p["key"], p["value"]))
            elif etype == "rpc.invoke":
                results.append(self.rpc_invoke(p["action"], p.get("args", [])))
            elif etype == "apm.app_status":
                results.append(self.set_app_status(p["appId"], p["status"], set_slot=p.get("setSlot", True)))
            elif etype in ("apm.launch_ok", "apm.launch_refused", "apm.launch"):
                _st, body = self.launch_app(p["appId"], route=p.get("route", "1"))
                results.append(body)
            elif etype == "apm.return":
                results.append(self.return_home())
        return results


def make_handler(state: MockTvIpcState) -> type[BaseHTTPRequestHandler]:
    class MockTvIpcHandler(BaseHTTPRequestHandler):
        def log_message(self, fmt: str, *args: Any) -> None:
            return

        def _send_json(self, status: int, body: dict[str, Any]) -> None:
            blob = json.dumps(body, indent=2).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Access-Control-Allow-Origin", state.profile["phoenix"].get("cors", "*"))
            self.send_header("Content-Length", str(len(blob)))
            self.end_headers()
            self.wfile.write(blob)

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
            qs = urllib.parse.parse_qs(parsed.query)
            if parsed.path == "/":
                status, body = state.phoenix_request("root")
                self._send_json(status, body)
                return
            if parsed.path == "/profile":
                self._send_json(HTTPStatus.OK, state.profile)
                return
            if parsed.path == "/apm/status":
                self._send_json(HTTPStatus.OK, state.apm_status_snapshot())
                return
            if parsed.path == "/apm/events":
                self._send_json(HTTPStatus.OK, {"events": state.events})
                return
            if parsed.path == "/rpc/get":
                key = (qs.get("key") or [""])[0]
                status, body = state.rpc_get(key)
                self._send_json(status, body)
                return
            if parsed.path == "/rpc/all":
                self._send_json(HTTPStatus.OK, {"ok": True, "rpc": state.rpc})
                return
            if parsed.path in ("/dd.xml", "/description.xml"):
                xml = state.ssdp_xml().encode("utf-8")
                self.send_response(HTTPStatus.OK)
                self.send_header("Content-Type", "application/xml; charset=utf-8")
                self.send_header("Content-Length", str(len(xml)))
                self.end_headers()
                self.wfile.write(xml)
                return
            self._send_json(HTTPStatus.NOT_FOUND, {"ok": False, "error": f"unknown path: {parsed.path}"})

        def do_POST(self) -> None:
            parsed = urllib.parse.urlparse(self.path)
            try:
                body = self._read_json()
            except ValueError as exc:
                self._send_json(HTTPStatus.BAD_REQUEST, {"ok": False, "error": f"invalid JSON: {exc}"})
                return

            if parsed.path == "/reset":
                state.reset()
                self._send_json(HTTPStatus.OK, {"ok": True, "model": state.profile["id"]})
                return
            if parsed.path == "/rpc/set":
                self._send_json(HTTPStatus.OK, state.rpc_set(str(body["key"]), body.get("value")))
                return
            if parsed.path == "/rpc/invoke":
                self._send_json(HTTPStatus.OK, state.rpc_invoke(str(body["action"]), list(body.get("args", []))))
                return
            if parsed.path == "/apm/app-status":
                snap = state.set_app_status(
                    str(body["appId"]),
                    str(body["status"]),
                    set_slot=bool(body.get("setSlot", True)),
                )
                self._send_json(HTTPStatus.OK, snap)
                return
            if parsed.path == "/apm/launch":
                status, resp = state.launch_app(
                    str(body.get("appId", "")),
                    route=str(body.get("route", "1")),
                    allow_idle_statuses=body.get("allowIdleStatuses"),
                )
                self._send_json(status, resp)
                return
            if parsed.path == "/apm/return":
                self._send_json(HTTPStatus.OK, state.return_home())
                return
            if parsed.path == "/app-service/call":
                status, resp = state.app_service_call(str(body.get("method", "")), body.get("params"))
                self._send_json(status, resp)
                return
            if parsed.path == "/phoenix/fileWrite":
                status, resp = state.phoenix_request("fileWrite", body)
                self._send_json(status, resp)
                return
            if parsed.path == "/phoenix/fileRead":
                status, resp = state.phoenix_request("fileRead", body)
                self._send_json(status, resp)
                return
            self._send_json(HTTPStatus.NOT_FOUND, {"ok": False, "error": f"unknown path: {parsed.path}"})

    return MockTvIpcHandler


def start_mock_ipc_server(
    profile_name_or_path: str | Path,
    *,
    host: str = "127.0.0.1",
    port: int = 0,
    record_path: Path | None = None,
) -> tuple[ThreadingHTTPServer, MockTvIpcState, threading.Thread]:
    profile = load_profile(profile_name_or_path)
    state = MockTvIpcState(profile, record_path=record_path)
    server = ThreadingHTTPServer((host, port), make_handler(state))
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    return server, state, thread


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Tier 2 Replayable Mock Vendor IPC Daemon.")
    parser.add_argument(
        "--profile",
        default="50A51HUV",
        help=f"Model profile id or JSON path (built-in: {', '.join(list_profile_ids())})",
    )
    parser.add_argument("--host", default="127.0.0.1", help="Bind host (default: 127.0.0.1)")
    parser.add_argument("--port", type=int, default=19009, help="Bind port (default: 19009)")
    parser.add_argument("--record", type=Path, default=None, help="Record JSONL event trace to file")
    parser.add_argument("--replay", type=Path, default=None, help="Replay a recorded JSONL event trace on startup")
    args = parser.parse_args(argv)

    profile = load_profile(args.profile)
    state = MockTvIpcState(profile, record_path=args.record)
    if args.replay is not None:
        replayed = state.replay_trace(args.replay)
        print(f"[mock_tv_ipc] Replayed {len(replayed)} event(s) from {args.replay}")

    server = ThreadingHTTPServer((args.host, args.port), make_handler(state))
    actual_port = server.server_address[1]
    print(
        f"[mock_tv_ipc] Serving {profile['id']} ({profile['firmware']}, {profile['soc']}) "
        f"on http://{args.host}:{actual_port}"
    )
    print(
        f"  UI stack: {profile['uiStack']['procName']} ({profile['uiStack']['ipcQueue']}/{profile['uiStack']['modelRpc']}), "
        f"initial APM slot: {state.status_app_id}={state.app_status}, "
        f"Phoenix gate: {profile['phoenix']['fileWriteGate']}"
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
