#!/usr/bin/env python3
"""Pair with a VIDAA TV and capture long-lived tokens.

Modern VIDAA firmware (2024+, transport_protocol 3290+) rejects the old static
MQTT login (`Not authorized` + an on-screen "app outdated" popup per attempt).
This tool walks the app-style handshake:

  dynamic credentials -> vidaa_app_connect -> TV shows 4-digit PIN
  -> authenticationcode -> gettoken -> tokenissuance -> tokens.json

Usage: venv/bin/python pair.py [tv-ip] [pin] [--brand BRAND] [--mac-case upper|lower|auto]
  tv-ip      required unless $HISENSE_HOST is set (there is no built-in default —
             the TV's address is DHCP-assigned and moves)
  pin        the 4-digit code shown on the TV; prompts on stdin if omitted
  --brand    OEM brand code for MQTT client_id/username (default: $TV_BRAND or 'his';
             e.g. 'tos' Toshiba, 'tve' Vestel-Toshiba, 'wel' HAAM/Welcome, or 'auto'
             to detect brand= from the TV's read-only UPnP/SSDP descriptor)
  --mac-case colon MAC casing for MQTT client_id (default: $TV_MAC_CASE or 'upper';
             use 'lower' for OEM sets such as HAAM 'wel' that require lowercase,
             or 'auto' to try upper then lower on rc=135)

Certificates: keys/vidaa_cert.pem + keys/vidaa_key.pem (from the official
app's El.p12 keystore) if present, else the 2018 RemoteNOW pair.
"""
import argparse
import hashlib
import json
import os
import queue
import re
import select
import socket
import ssl
import sys
import time
import urllib.request

import paho.mqtt.client as mqtt

HERE = os.path.dirname(os.path.abspath(__file__))
KEYS = os.path.join(HERE, "keys")
TOKENS_FILE = os.path.join(KEYS, "tokens.json")
HOST = os.environ.get("HISENSE_HOST", "")
PIN_ARG = None

# --- credential derivation (VIDAA dynamic auth) ------------------------------
CLIENT_ID_PATTERN = "38D65DC30F45109A369A86FCE866A85B"
MODERN_SALT = "h!i@s#$v%i^d&a*a"
STANDARD_SALT = "h*i&s%e!r^v0i1c9"
XOR_MASK = 6239759785777146216
TV_MAC = os.environ.get("TV_MAC", "")  # TV WiFi MAC — from its SSDP descriptor (see docs/models/50A51HUV/09.01O.P0813/findings/01-mqtt-bridge.md)
TV_BRAND = os.environ.get("TV_BRAND", "his")  # OEM brand (his, tos, tve, wel, or auto)
TV_MAC_CASE = os.environ.get("TV_MAC_CASE", "upper")  # upper, lower, or auto
BRAND_RE = re.compile(r"^[a-z0-9_-]{1,16}$")
XML_BRAND_RE = re.compile(r"\bbrand\s*=\s*([A-Za-z0-9_-]{1,16})", re.IGNORECASE)
UPNP_DESCRIPTOR_PATHS = (
    (38400, "/MediaServer/rendererdevicedesc.xml"),
    (18400, "/MediaServer/rendererdevicedesc.xml"),
    (3366, "/dd.xml"),
)


def normalize_brand(brand=None):
    """Normalize an OEM brand code (defaults to $TV_BRAND or 'his')."""
    val = TV_BRAND if brand is None else brand
    val = (val or "his").strip().lower()
    if not BRAND_RE.match(val):
        raise ValueError(f"invalid brand {val!r}; expected 1-16 chars [a-z0-9_-]")
    return val


def normalize_mac_case(mac_case=None):
    """Normalize MAC casing mode: 'upper', 'lower', or 'auto'."""
    val = TV_MAC_CASE if mac_case is None else mac_case
    val = (val or "upper").strip().lower()
    if val not in ("upper", "lower", "auto"):
        raise ValueError(f"invalid mac_case {val!r}; expected upper, lower, or auto")
    return val


def find_brand_in_xml(xml_text):
    """Extract an explicit brand=<token> from a UPnP/SSDP XML descriptor, or None."""
    if not xml_text:
        return None
    m = XML_BRAND_RE.search(xml_text)
    if not m:
        return None
    brand = m.group(1).strip().lower()
    return brand if BRAND_RE.match(brand) else None


def parse_brand_from_xml(xml_text, default="his"):
    """Parse brand=<token> from a UPnP/SSDP XML descriptor, falling back to default."""
    return find_brand_in_xml(xml_text) or default


def _fetch_url_text(url, timeout=2.0):
    try:
        with urllib.request.urlopen(url, timeout=timeout) as resp:
            return resp.read(65536).decode("utf-8", errors="replace")
    except Exception:
        return None


def _ssdp_locations_for_host(host, timeout=2.0):
    """Return unique SSDP LOCATION URLs advertised by host."""
    locs = []
    seen = set()
    mcast = ("239.255.255.250", 1900)
    targets = ("ssdp:all", "upnp:rootdevice")
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 2)
            s.settimeout(0.4)
            for st in targets:
                msg = (
                    "M-SEARCH * HTTP/1.1\r\n"
                    "HOST: 239.255.255.250:1900\r\n"
                    'MAN: "ssdp:discover"\r\n'
                    "MX: 1\r\n"
                    f"ST: {st}\r\n\r\n"
                ).encode("ascii")
                try:
                    s.sendto(msg, mcast)
                except OSError:
                    return locs
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                try:
                    data, addr = s.recvfrom(4096)
                except socket.timeout:
                    continue
                if addr[0] != host:
                    continue
                text = data.decode("latin-1", errors="replace")
                m = re.search(r"(?mi)^LOCATION:\s*(\S+)", text)
                if not m:
                    continue
                loc = m.group(1).strip()
                if loc not in seen:
                    seen.add(loc)
                    locs.append(loc)
    except OSError:
        pass
    return locs


def detect_brand(host, timeout=2.0):
    """Detect the TV's OEM brand= from read-only UPnP/SSDP descriptors, else 'his'."""
    for port, path in UPNP_DESCRIPTOR_PATHS:
        xml_text = _fetch_url_text(f"http://{host}:{port}{path}", timeout=timeout)
        found = find_brand_in_xml(xml_text)
        if found:
            return found
    for loc in _ssdp_locations_for_host(host, timeout=timeout):
        xml_text = _fetch_url_text(loc, timeout=timeout)
        found = find_brand_in_xml(xml_text)
        if found:
            return found
    return "his"


def format_colon_mac(mac, mac_case="upper"):
    """Convert a 12-hex-char SSDP MAC (e.g. 'e85177e4d412') to colon form."""
    mode = normalize_mac_case(mac_case)
    clean = mac.replace(":", "").replace("-", "").strip().upper()
    if len(clean) == 12 and all(c in "0123456789ABCDEF" for c in clean):
        formatted = ":".join(clean[i:i + 2] for i in range(0, 12, 2))
        return formatted.lower() if mode == "lower" else formatted
    return mac


def creds(profile, mac=None, brand=None, mac_case=None):
    mac = TV_MAC if mac is None else mac
    brand = normalize_brand(brand)
    if brand == "auto":
        brand = "his"
    mode = normalize_mac_case(mac_case)
    if ":" in mac:
        mac = mac.lower() if mode == "lower" else mac.upper()
    ts = int(time.time())
    digest = hashlib.md5(f"{CLIENT_ID_PATTERN}${mac}".encode()).hexdigest().upper()
    client_id = f"{mac}${brand}${digest[:6]}_vidaacommon_001"
    if profile == "legacy":
        return client_id, "hisenseservice", "multimqttservice"
    if profile == "modern":
        salt, username = MODERN_SALT, f"{brand}${ts ^ XOR_MASK}"
    elif profile == "middle":
        salt, username = STANDARD_SALT, f"{brand}${ts ^ XOR_MASK}"
    else:  # standard / remotenow
        salt, username = STANDARD_SALT, f"{brand}${ts}"
    digit_sum = sum(int(c) for c in str(ts)) % 10
    salt_hash = hashlib.md5(f"his{digit_sum}{salt}".encode()).hexdigest().upper()
    password = hashlib.md5(f"{ts}${salt_hash[:6]}".encode()).hexdigest().upper()
    return client_id, username, password

def cert_paths():
    modern = (os.path.join(KEYS, "vidaa_cert.pem"), os.path.join(KEYS, "vidaa_key.pem"))
    if all(os.path.isfile(p) for p in modern):
        return modern
    return (os.path.join(KEYS, "rcm_certchain_pem.cer"), os.path.join(KEYS, "rcm_pem_privkey.pkcs8"))

PROFILES = ["modern", "middle", "standard", "legacy"]

class Pairer:
    def __init__(self, profile, host=None, mac=None, brand=None, mac_case=None):
        self.profile = profile
        self.host = host or HOST
        self.mac = TV_MAC if mac is None else mac
        self.brand = normalize_brand(brand)
        self.mac_case = normalize_mac_case(mac_case)
        self.client_id, self.username, self.password = creds(
            profile, mac=self.mac, brand=self.brand, mac_case=self.mac_case
        )
        self.rc = None
        self.pushes = queue.Queue()
        cert, key = cert_paths()
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE
        ctx.load_cert_chain(certfile=cert, keyfile=key)
        c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=self.client_id,
                        clean_session=True, protocol=mqtt.MQTTv311)
        c.username_pw_set(username=self.username, password=self.password)
        c.tls_set_context(ctx)
        c.on_connect = self._on_connect
        c.on_message = self._on_message
        self.c = c

    def _on_connect(self, client, userdata, flags, reason_code, properties=None):
        self.rc = int(getattr(reason_code, "value", reason_code))

    def _on_message(self, client, userdata, msg):
        try:
            payload = json.loads(msg.payload.decode())
        except Exception:
            payload = {"_raw": msg.payload.decode(errors="replace")}
        self.pushes.put((msg.topic.rsplit("/", 1)[-1], payload))

    def connect(self, timeout=6):
        self.c.connect(self.host, 36669, 30)
        self.c.loop_start()
        deadline = time.time() + timeout
        while time.time() < deadline and self.rc is None:
            time.sleep(0.1)
        return self.rc == 0

    def subscribe_pairing_topics(self):
        # some firmware denies wildcard subscriptions — use exact topics
        base = f"/remoteapp/mobile/{self.client_id}/"
        self.c.on_subscribe = lambda c, u, mid, grants, *a: print(
            f"  suback grants: {grants}", flush=True)
        self.c.subscribe([
            (base + "ui_service/data/authentication", 0),
            (base + "ui_service/data/authenticationcode", 0),
            (base + "ui_service/data/authenticationcodeclose", 0),
            (base + "ui_service/data/authenticationcodetoast", 0),
            (base + "ui_service/data/vidaa_app_connect", 0),
            (base + "platform_service/data/tokenissuance", 0),
            (base + "platform_service/data/gettoken", 0),
        ])

    def stop(self):
        try:
            self.c.loop_stop()
            self.c.disconnect()
        except Exception:
            pass

def wait_for(q, want_topic, timeout):
    return wait_for_any(q, (want_topic,), timeout)

def wait_for_any(q, want_topics, timeout):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            topic, payload = q.get(timeout=max(0.1, deadline - time.time()))
        except queue.Empty:
            break
        if topic in want_topics:
            return payload
    return None

def pair(host=None, pin_arg=None, brand=None, mac_case=None):
    host = host or HOST
    if not host:
        sys.exit("usage: pair.py <tv-ip> [pin] [--brand BRAND] [--mac-case upper|lower|auto]   (or set HISENSE_HOST)")
    pin_arg = pin_arg if pin_arg is not None else PIN_ARG

    active_brand = normalize_brand(brand)
    if active_brand == "auto":
        active_brand = detect_brand(host)
        print(f"auto-detected brand={active_brand}", flush=True)
    active_mac_case = normalize_mac_case(mac_case)
    initial_case = "lower" if active_mac_case == "lower" else "upper"

    print(
        f"TV: {host}, brand: {active_brand}, mac_case: {active_mac_case}, "
        f"cert: {'vidaa (2024)' if 'vidaa_cert' in str(cert_paths()) else 'RemoteNOW (2018)'}"
    )
    tokens = None
    saw_rc135 = False
    active_mac = TV_MAC
    for profile in PROFILES:
        attempt_case = initial_case
        p = Pairer(profile, host=host, mac=active_mac, brand=active_brand, mac_case=attempt_case)
        print(f"[{profile}] connecting as {p.username} (client_id={p.client_id}) ...", flush=True)
        if not p.connect():
            # U6 / transport_protocol=3160 (e.g. 65U8HAU V0000.06.29X.P0813) rejects
            # unformatted 12-hex-char SSDP MACs with rc=133 (Client Identifier not valid)
            # and requires colon-separated XX:XX:XX:XX:XX:XX.
            colon_mac = format_colon_mac(active_mac, mac_case=attempt_case)
            if p.rc == 133 and colon_mac != active_mac:
                p.stop()
                active_mac = colon_mac
                print(f"[{profile}] rc=133 (Client Identifier not valid) — retrying with colon-formatted TV_MAC={active_mac}", flush=True)
                p = Pairer(profile, host=host, mac=active_mac, brand=active_brand, mac_case=attempt_case)
                if not p.connect():
                    if p.rc == 135:
                        saw_rc135 = True
                    print(f"[{profile}] rejected (rc={p.rc}); next profile", flush=True)
                    p.stop()
                    continue
            elif p.rc == 135 and active_mac_case == "auto" and ":" in active_mac and active_mac.lower() != active_mac.upper():
                p.stop()
                attempt_case = "lower"
                print(f"[{profile}] rc=135 — retrying with lowercase colon MAC (--mac-case auto)", flush=True)
                p = Pairer(profile, host=host, mac=active_mac, brand=active_brand, mac_case=attempt_case)
                if not p.connect():
                    if p.rc == 135:
                        saw_rc135 = True
                    print(f"[{profile}] rejected (rc={p.rc}) — TV shows the 'outdated app' popup; next profile")
                    p.stop()
                    continue
            else:
                if p.rc == 135:
                    saw_rc135 = True
                print(f"[{profile}] rejected (rc={p.rc}) — TV shows the 'outdated app' popup; next profile")
                p.stop()
                continue
        print(f"[{profile}] MQTT session established", flush=True)
        p.subscribe_pairing_topics()
        time.sleep(0.5)
        # trigger the PIN dialog ONCE (re-triggering rotates the code)
        p.c.publish(f"/remoteapp/tv/ui_service/{p.client_id}/actions/vidaa_app_connect",
                    '{"app_version":2,"connect_result":0,"device_type":"Mobile App"}')
        dialog = wait_for_any(p.pushes, ("authentication", "authenticationcode"), 6)
        print(f"[{profile}] PIN dialog push: {dialog}", flush=True)
        print(f"\n>>> LOOK AT THE TV — enter the 4-digit code shown there (stdin or {os.path.join(KEYS, '.pin')}) <<<", flush=True)
        pin = pin_arg
        pin_file = os.path.join(KEYS, ".pin")
        deadline = time.time() + 240
        while not (pin and len(pin) == 4 and pin.isdigit()):
            # surface whatever the TV pushes while we wait (no re-trigger: it rotates the PIN)
            try:
                topic, payload = p.pushes.get(timeout=0.3)
                print(f"  push {topic}: {str(payload)[:140]}", flush=True)
                if topic == "authenticationcodeclose":
                    print("TV closed the PIN dialog (~30s window expired); rerun and submit within 30s")
                    p.stop()
                    sys.exit(2)
                continue  # pushes during wait are informational; keep looping for pin
            except queue.Empty:
                pass
            if sys.stdin and sys.stdin.isatty():
                try:
                    r, _, _ = select.select([sys.stdin], [], [], 0.1)
                except (OSError, ValueError):
                    r = []  # Windows: select() accepts sockets only; use argv PIN or keys/.pin
                if r:
                    line = sys.stdin.readline().strip()
                    if len(line) == 4 and line.isdigit():
                        pin = line
                        break
            try:
                pin = open(pin_file).read().strip()
            except OSError:
                pin = None
            if pin and len(pin) == 4 and pin.isdigit():
                os.remove(pin_file)
                break
            if time.time() > deadline:
                print("timed out waiting for PIN; rerun")
                p.stop()
                sys.exit(2)
        if not (pin and len(pin) == 4 and pin.isdigit()):
            pin = pin_arg
        p.c.publish(f"/remoteapp/tv/ui_service/{p.client_id}/actions/authenticationcode",
                    json.dumps({"authNum": int(pin)}))
        print(f"[{profile}] PIN submitted — waiting for validation", flush=True)
        result = None
        deadline = time.time() + 15
        while time.time() < deadline:
            try:
                topic, payload = p.pushes.get(timeout=max(0.1, deadline - time.time()))
            except queue.Empty:
                break
            print(f"  push {topic}: {str(payload)[:140]}", flush=True)
            if topic == "authenticationcode" and isinstance(payload, dict):
                result = payload
                break
        if not isinstance(result, dict) or int(result.get("result", 0)) != 1:
            print(f"[{profile}] PIN rejected: {result}")
            p.stop()
            sys.exit(3)
        print(f"[{profile}] PIN accepted — requesting tokens")
        p.c.publish(f"/remoteapp/tv/platform_service/{p.client_id}/data/gettoken", '{"refreshtoken": ""}')
        # NOTE: only publish authenticationcodeclose AFTER result == 1; sending it
        # on an unverified PIN popup on V0000.06.29X.P0813 hides the dialog without
        # releasing hisenseUI's modal input grab.
        p.c.publish(f"/remoteapp/tv/ui_service/{p.client_id}/actions/authenticationcodeclose")
        tok = wait_for(p.pushes, "tokenissuance", 15) or wait_for(p.pushes, "gettoken", 5)
        p.stop()
        if isinstance(tok, dict) and tok.get("accesstoken"):
            tokens = tok
            tokens["_profile"] = profile
            tokens["_username"] = p.username
            tokens["_client_id"] = p.client_id
            tokens["brand"] = active_brand
            break
        print(f"[{profile}] no token issuance; trying next profile")

    if not tokens:
        if saw_rc135:
            print(
                f"HINT: rc=135 ('outdated app') with brand={active_brand!r} / mac_case={active_mac_case!r}. "
                "OEM VIDAA TVs (e.g. Toshiba/Vestel/HAAM) reject the default 'his' brand; retry with "
                "--brand auto (or TV_BRAND=tos|tve|wel) and/or --mac-case lower (TV_MAC_CASE=lower)."
            )
        print("FAILED: no profile produced tokens. See tv/vidaa/README (cert requirements).")
        sys.exit(4)

    with open(TOKENS_FILE, "w") as f:
        json.dump(tokens, f, indent=2)
    os.chmod(TOKENS_FILE, 0o600)
    print(f"PAIRED — tokens.json written (profile={tokens['_profile']}, brand={tokens['brand']}, "
          f"access valid {tokens.get('accesstoken_duration_day', '?')} days)")
    return True


def parse_args(argv=None):
    parser = argparse.ArgumentParser(description="Pair with a VIDAA TV and capture long-lived tokens.")
    parser.add_argument("host", nargs="?", default=os.environ.get("HISENSE_HOST", ""),
                        help="TV IP address (or set HISENSE_HOST)")
    parser.add_argument("pin", nargs="?", default=None,
                        help="4-digit PIN shown on the TV (prompts on stdin if omitted)")
    parser.add_argument("--brand", default=None,
                        help="OEM brand code (default: $TV_BRAND or 'his'; e.g. tos, tve, wel, or auto)")
    parser.add_argument("--mac-case", dest="mac_case", default=None,
                        choices=("upper", "lower", "auto"),
                        help="colon MAC casing (default: $TV_MAC_CASE or 'upper')")
    return parser.parse_args(argv)


def main(argv=None):
    args = parse_args(argv)
    pair(args.host, args.pin, brand=args.brand, mac_case=args.mac_case)

if __name__ == "__main__":
    main()
