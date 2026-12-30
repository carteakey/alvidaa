#!/usr/bin/env bash
# Repo health check — read-only, safe to run any time.
#
#   1. generated tables and the contributor list match their JSON sources
#      (inventory, exploits), and the inventory generator passes its tests
#   2. every tracked python file parses
#   3. every tracked shell script passes `bash -n`
#   4. every relative markdown link resolves
#   5. docs site renders
#   6. every model guide is indexed
#   7. no secrets or vendor binaries
#   8. no duplicate firmware rows in the inventory
#   9. inventory capability values stay in the status vocabulary
#  10. no payloads from scripts/payloads.deny are tracked
#
# Usage: scripts/check.sh          (from any directory)
# Exit 0 = clean, 1 = at least one failure. Writes nothing to the tree.
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT" || exit 1
fail=0

step() { printf '\n==> %s\n' "$*"; }

step "1/10 generated tables and contributors vs JSON sources"
python3 scripts/gen-inventory.py --check || fail=1
python3 scripts/gen-exploits.py --check || fail=1
python3 scripts/test_gen_inventory.py || fail=1

step "2/10 python syntax"
python3 - <<'PY' || fail=1
import ast, subprocess, sys

raw = subprocess.run(["git", "ls-files", "-z", "*.py"],
                     capture_output=True, check=True).stdout
files = [p.decode() for p in raw.split(b"\0") if p]
bad = []
for path in files:
    try:
        ast.parse(open(path, encoding="utf-8").read(), filename=path)
    except SyntaxError as e:
        bad.append(f"   FAIL {path}:{e.lineno}: {e.msg}")
    except OSError as e:
        bad.append(f"   FAIL {path}: {e.strerror or e}")
print("\n".join(bad) if bad else f"   {len(files)} files parsed")
sys.exit(1 if bad else 0)
PY

step "3/10 shell syntax"
shells=0
while IFS= read -r f; do
  shells=$((shells + 1))
  bash -n "$f" || { echo "   FAIL $f"; fail=1; }
done < <(git ls-files '*.sh')
echo "   $shells scripts checked"

step "4/10 relative markdown links"
python3 - <<'PY' || fail=1
import pathlib, re, subprocess, sys

raw = subprocess.run(["git", "ls-files", "-z", "*.md"],
                     capture_output=True, check=True).stdout
files = [pathlib.Path(p.decode()) for p in raw.split(b"\0") if p]
link = re.compile(r'\[[^\]]*\]\(([^)]+)\)')
skip = ("http://", "https://", "mailto:", "tel:")
bad = []
for doc in files:
    # Archived research notes keep their original tree-relative links; they
    # are not part of the public navigation.
    if "source" in doc.parts:
        continue
    try:
        text = doc.read_text(encoding="utf-8", errors="ignore")
    except OSError as e:
        bad.append(f"   FAIL {doc}: {e.strerror or e}")
        continue
    for target in link.findall(text):
        target = target.split("#", 1)[0].strip()
        if not target or target.startswith(skip):
            continue
        if not (doc.parent / target).resolve().exists():
            bad.append(f"   FAIL {doc} -> {target}")
print("\n".join(bad) if bad else f"   {len(files)} markdown files checked")
sys.exit(1 if bad else 0)
PY

step "5/10 docs site (needs: pip install markdown)"
if python3 -c "import markdown" 2>/dev/null; then
  python3 scripts/gen-site.py --check || fail=1
  python3 scripts/test_compatibility.py || fail=1
else
  echo "   skipped — python3 -m pip install markdown"
fi

step "6/10 model guides are indexed"
python3 - <<'PY' || fail=1
import pathlib, sys

root = pathlib.Path("docs/models")
index = (root / "README.md").read_text(encoding="utf-8")
guides = sorted(root.glob("*/*/README.md"))
missing = [f"   FAIL {g.relative_to(root).as_posix()} is not linked from docs/models/README.md"
           for g in guides if g.relative_to(root).as_posix() not in index]
print("\n".join(missing) if missing else f"   {len(guides)} guides indexed")
sys.exit(1 if missing else 0)
PY

step "7/10 no secrets, MACs, or vendor binaries"
python3 - <<'PY' || fail=1
import pathlib, re, subprocess, sys

LIMIT = 2 * 1024 * 1024
BAD_EXT = {".ipk", ".apk", ".pkg", ".img", ".elf", ".so", ".o", ".a", ".bin", ".ko", ".deb"}
SKIP = ("tools/sanitize/",)  # test fixtures carry deliberate key material
# built from a prefix so this file does not match itself
MARK = b"-----BEGIN "
PATTERNS = (MARK + b"OPENSSH PRIVATE KEY", MARK + b"RSA PRIVATE KEY",
            MARK + b"EC PRIVATE KEY", MARK + b"PGP PRIVATE KEY",
            MARK + b"CERTIFICATE")
IMAGES = {".png", ".jpg", ".jpeg", ".webp", ".ico", ".gif"}
MAC_RE = re.compile(r"\b(?:[0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}\b")
PLACEHOLDER_MACS = {
    "00:00:00:00:00:00",
    "ff:ff:ff:ff:ff:ff",
    "aa:bb:cc:dd:ee:ff",
    "11:22:33:44:55:66",
    "de:ad:be:ef:00:01",
}

files = [p for p in subprocess.run(["git", "ls-files", "-z"], capture_output=True,
                                   check=True).stdout.split(b"\0") if p]
bad = []
for raw in files:
    path = raw.decode()
    if path.startswith(SKIP):
        continue
    f = pathlib.Path(path)
    if f.suffix.lower() in BAD_EXT:
        bad.append(f"   FAIL {path}: vendor/binary artifact")
        continue
    if f.stat().st_size > LIMIT:
        bad.append(f"   FAIL {path}: {f.stat().st_size // 1024} KB (limit 2048)")
        continue
    if f.suffix.lower() in IMAGES:
        continue
    blob = f.read_bytes()
    for pat in PATTERNS:
        if pat in blob:
            bad.append(f"   FAIL {path}: contains '{pat.decode()}'")
            break
    if path.startswith("docs/models/") and f.suffix.lower() == ".md":
        text = blob.decode("utf-8", errors="ignore")
        for m in MAC_RE.findall(text):
            if m.lower() not in PLACEHOLDER_MACS:
                bad.append(f"   FAIL {path}: raw MAC address '{m}' — replace with a placeholder like <tv-wifi-mac>")
                break
print("\n".join(bad) if bad else f"   {len(files)} files scanned")
sys.exit(1 if bad else 0)
PY

step "8/10 no duplicate firmware rows"
python3 - <<'PY' || fail=1
# Two layers, both hard failures (this is how 43Q60SEVS nearly landed as a
# second entry for 09.60W.Q0612):
#   a) normalized id collision — lowercase + whitespace collapse;
#   b) same base firmware (id minus a trailing parenthetical qualifier) with
#      model-alias strings (one normalized model contains the other).
import json, re, sys

def norm_id(s):
    return re.sub(r"\s+", " ", s.strip().lower())

def base_fw(s):
    base = norm_id(re.sub(r"\(.*$", "", s).strip())
    # the vendor V-string and the shorthand are the same firmware:
    # V0000.09.60W.Q0612 == 09.60W.Q0612
    return re.sub(r"^v\d{2,4}\.", "", base)

def norm_model(s):
    return re.sub(r"[^a-z0-9]", "", s.lower())

try:
    inv = json.load(open("docs/research/inventory.json", encoding="utf-8"))
except (OSError, ValueError) as e:
    print(f"   FAIL inventory.json unreadable: {e}")
    sys.exit(1)

rows = []
for f in inv.get("firmwares", []):
    rid = f.get("id", "")
    nm = norm_model(f.get("model", ""))
    rows.append((norm_id(rid), base_fw(rid), nm, rid, f.get("model", "?")))

bad = []
seen = {}
for nid, _base, _nm, rid, _rm in rows:
    if nid in seen:
        bad.append(f"   FAIL duplicate firmware id {rid!r} — already present as {seen[nid]!r}")
    else:
        seen[nid] = rid

by_base = {}
for _nid, base, nm, _rid, rm in rows:
    if nm:
        by_base.setdefault(base, []).append((nm, rm))
for base, models in by_base.items():
    for i in range(len(models)):
        for j in range(i + 1, len(models)):
            a, b = models[i][0], models[j][0]
            if a in b or b in a:
                bad.append(f"   FAIL firmware {base!r}: model alias collision — "
                           f"{models[i][1]!r} vs {models[j][1]!r}")

print("\n".join(bad) if bad else f"   {len(rows)} rows, no collisions")
sys.exit(1 if bad else 0)
PY

step "9/10 capability status vocabulary"
python3 - <<'PY' || fail=1
# The matrix columns are machine-readable, which only holds while every
# capability value is exactly one vocabulary token. Drift looks like
# "achieved + boot-persistent (...)" — prose belongs in the row's
# capability_detail object, which TESTED-MODELS.md renders.
import json, sys

VOCAB = {"working", "trial", "partial", "gated", "closed", "open", "armed", "achieved",
         "blocked", "untested", "n-a"}

try:
    inv = json.load(open("docs/research/inventory.json", encoding="utf-8"))
except (OSError, ValueError) as e:
    print(f"   FAIL inventory.json unreadable: {e}")
    sys.exit(1)

legend = set(inv.get("capabilities", {})) - {"notes"}
bad, checked = [], 0
for f in inv.get("firmwares", []):
    row = f"{f.get('model', '?')} {f.get('id', '?')}"
    for cap, val in f.get("capabilities", {}).items():
        if cap == "notes":
            if not isinstance(val, str):
                bad.append(f"   FAIL {row}: notes must be a string")
            continue
        checked += 1
        if cap not in legend:
            bad.append(f"   FAIL {row}: capability {cap!r} is not in the legend "
                       f"(add it to 'capabilities' and the skill together)")
        if not isinstance(val, str) or val.strip() not in VOCAB:
            bad.append(f"   FAIL {row}: {cap}={val!r} is not one of "
                       f"{' '.join(sorted(VOCAB))} — move the prose to capability_detail")
    detail = f.get("capability_detail", {})
    if not isinstance(detail, dict):
        bad.append(f"   FAIL {row}: capability_detail must be an object")
        continue
    if f.get("capabilities", {}).get("launcher") == "working" and "launcher" not in detail:
        bad.append(f"   FAIL {row}: describe the external LAN host test in capability_detail.launcher")
    for cap, text in detail.items():
        if cap not in legend:
            bad.append(f"   FAIL {row}: capability_detail key {cap!r} is not in the legend")
        if not isinstance(text, str) or not text.strip():
            bad.append(f"   FAIL {row}: capability_detail.{cap} must be a non-empty string")
        elif cap not in f.get("capabilities", {}):
            bad.append(f"   FAIL {row}: capability_detail.{cap} has no matching capability")

print("\n".join(bad) if bad else f"   {checked} capability cells, all in vocabulary")
sys.exit(1 if bad else 0)
PY

step "10/10 no payloads from the denylist"
bash scripts/check-payloads.sh || fail=1

if [ "$fail" -eq 0 ]; then
  printf '\nOK — repo checks clean\n'
else
  printf '\nFAILED — see above\n'
fi
exit "$fail"
