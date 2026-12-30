#!/usr/bin/env python3
"""Render the firmware inventory (docs/research/inventory.json) into the human tables.

Updates, between generated markers:
  - README.md:                              build, verified-build and guide counts
  - docs/research/10-patched-firmware-playbook.md:       the generation status table
  - docs/research/TESTED-MODELS.md:         the verified and unconfirmed matrices
                                            + the per-unit status detail

Rows are split into the two matrices by is_verified(): a row is verified when it
names a concrete model and firmware and records at least one confirmed positive
result on that exact build. Everything else is unconfirmed. The rule is spelled
out for readers above the tables in TESTED-MODELS.md.

Capability values in the JSON are a single vocabulary token each; the prose that
explains *why* lives in the optional per-row "capability_detail" object and is
rendered into TESTED-MODELS.md. Single source of truth is the JSON — never
hand-edit the rendered tables.
Usage: scripts/gen-inventory.py [--check]  (--check fails if output would change)
"""
import json, pathlib, re, sys, os

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
INV = os.path.join(ROOT, "docs", "research", "inventory.json")
README = os.path.join(ROOT, "README.md")
PLAYBOOK = os.path.join(ROOT, "docs", "research", "10-patched-firmware-playbook.md")
TESTED = os.path.join(ROOT, "docs", "research", "TESTED-MODELS.md")

MARK = ("<!-- INVENTORY:START -->", "<!-- INVENTORY:END -->")
MARK_DETAIL = ("<!-- INVENTORY_DETAIL:START -->", "<!-- INVENTORY_DETAIL:END -->")

# Verified vs unconfirmed, the one rule the tables and the site filter share:
#
#   verified   = a concrete model and firmware, plus at least one capability that
#                a tester confirmed on that exact build: `working` or `achieved`.
#   unconfirmed = everything else: an unknown or self-flagged identity, or no
#                confirmed result, so the row only carries `untested`, `trial`,
#                `partial`, `blocked` or a neutral observation
#                (`open`, `closed`, `gated`, `armed`, `n-a`).
#
# A trial run is explicitly not a verified result, and `notes` is prose rather
# than a capability, so it never counts.
VERIFIED_STATUSES = frozenset({"working", "achieved"})
UNKNOWN_IDENTITY = frozenset({"", "?"})
IDENTITY_CAVEATS = ("unconfirmed", "not read", "not probed")

MATRIX_COLS = ("| Model | Region | SoC | VIDAA OS | Firmware | `transport_protocol` | Browser | "
               "External Launcher | Native Launcher (DirectFB) | Legacy Native Home | Root chain | Tested by |")
MATRIX_SEP = "|" + " --- |" * (MATRIX_COLS.count("|") - 1)

def esc(s):
    return str(s).replace("|", "\\|")

def format_contributor(u):
    if isinstance(u, dict):
        name = u.get("name", "")
        url = u.get("url")
        if not url:
            if "github" in u:
                url = f"https://github.com/{u['github']}"
                name = name or f"@{u['github']}"
            elif "reddit" in u:
                url = f"https://reddit.com/user/{u['reddit']}"
                name = name or f"u/{u['reddit']}"
        if url and name:
            return f"[{esc(name)}]({url})"
        return esc(name or url or "")

    s = str(u).strip()
    if s.startswith(("gh:", "github:")):
        h = s.split(":", 1)[1].strip()
        return f"[@{esc(h)}](https://github.com/{h})"
    if s.startswith(("reddit:", "u/")):
        h = s.split(":", 1)[1].strip() if ":" in s else s[2:].strip()
        return f"[u/{esc(h)}](https://reddit.com/user/{h})"
    if s.startswith("@"):
        h = s[1:].strip()
        return f"[@{esc(h)}](https://github.com/{h})"
    if s.startswith("http://") or s.startswith("https://"):
        return f"[{esc(s)}]({s})"
    return f"@{esc(s)}"

def attribution(f):
    names = f.get("tested_by", [])
    return ", ".join(format_contributor(u) for u in names) if names else "community report (name pending)"

def is_verified(f):
    """True when the row names a concrete build and confirms at least one result.

    The identity is concrete when the model and firmware are known and the row
    does not flag itself unconfirmed (for example a `?` model, or a firmware
    string that says the build date was never read). One confirmed capability is
    enough: a row verified only for pairing is still verified for pairing, and
    its other columns keep saying what was actually tested.
    """
    model = str(f.get("model") or "").strip()
    firmware = str(f.get("id") or "").strip()
    if model in UNKNOWN_IDENTITY or firmware in UNKNOWN_IDENTITY:
        return False
    identity = f"{model} {firmware}".lower()
    if any(caveat in identity for caveat in IDENTITY_CAVEATS):
        return False
    caps = f.get("capabilities") or {}
    return any(status in VERIFIED_STATUSES for key, status in caps.items() if key != "notes")


def split_firmwares(fw):
    """Partition rows into (verified, unconfirmed), keeping inventory order."""
    verified, unconfirmed = [], []
    for f in fw:
        (verified if is_verified(f) else unconfirmed).append(f)
    return verified, unconfirmed


def tested_models_row(f):
    return "| {model} | {region} | {soc} | {vidaa_os} | {id} | {tp} | {browser} | " \
           "{launcher} | {directfb} | {native_home} | {root} | {by} |".format(
               model=esc(f["model"]), region=esc(f.get("region", "?")),
               soc=esc(f["soc"]), vidaa_os=esc(f.get("vidaa_os", "?")),
               id=esc(f["id"]), tp=esc(f.get("transport_protocol", "?")),
               browser=esc(f.get("browser", "?")),
               launcher=f["capabilities"].get("launcher", "untested"),
               directfb=f["capabilities"].get("directfb", "untested"),
               native_home=f["capabilities"].get("native_home", "untested"),
               root=f["capabilities"].get("root", "untested"),
               by=attribution(f))


def tested_models_table(fw):
    """One matrix table for a set of rows, where there is room to read it."""
    rows = [tested_models_row(f) for f in fw]
    return "\n".join([MATRIX_COLS, MATRIX_SEP] + rows)


def tested_models_block(fw):
    """The full matrix for TESTED-MODELS.md: verified builds, then unconfirmed."""
    blocks = []
    for heading, rows in zip(("Verified", "Unconfirmed"), split_firmwares(fw)):
        count = f"{len(rows)} build{'' if len(rows) == 1 else 's'}"
        table = tested_models_table(rows) if rows else "_No rows in this table._"
        blocks.append(f"### {heading}\n\n**{count}.**\n\n{table}")
    return "\n\n".join(blocks)


def tested_models_detail(fw, legend):
    """Per-unit prose behind the matrix tokens, for TESTED-MODELS.md.

    Only capabilities that carry detail are listed, in legend order, so the
    matrix stays machine-readable (one vocabulary token per capability) and the
    measurement that produced the token stays next to it.
    """
    order = [k for k in legend if k != "notes"]
    blocks = []
    for f in fw:
        detail = f.get("capability_detail") or {}
        if not detail:
            continue
        caps = f["capabilities"]
        keys = [k for k in order if k in detail] + sorted(k for k in detail if k not in order)
        lines = [f"**{esc(f['model'])} — {esc(f['id'])}**"]
        for k in keys:
            status = caps.get(k, "untested")
            lines.append(f"- `{k}` **{status}** — {esc(detail[k])}")
        blocks.append("\n".join(lines))
    return "\n\n".join(blocks)


def playbook_table(fw):
    cols = "| Generation | SoC | Traversal (`../`) | `fileWrite` | Identity gate | euladpp | Root | Source |"
    sep = "| --- | --- | --- | --- | --- | --- | --- | --- |"
    rows = []
    for f in fw:
        c = f["capabilities"]
        rows.append(
            "| {gen} ({model}, {region}) | {soc} | {trav} | {write} | {gate} | {eula} | {root} | {by} |".format(
                gen=esc(f["id"]), model=esc(f["model"]), region=esc(f.get("region", "?")),
                soc=esc(f["soc"]), trav=c.get("file_bridge_traversal", "untested"),
                write=c.get("file_bridge_write", "untested"),
                gate=c.get("identity_gate", "untested"),
                eula=c.get("euladpp_untar", "untested"),
                root=c.get("root", "untested"),
                by=attribution(f)))
    return "\n".join([cols, sep] + rows)

def replace_between(text, start, end, new):
    s = text.index(start)
    e = text.index(end)
    return text[:s + len(start)] + "\n" + new + "\n" + text[e:]


def sync_counts(text, counts):
    for key, value in counts.items():
        pattern = rf"(<!-- COUNT:{key} -->).*?(<!-- /COUNT:{key} -->)"
        text, count = re.subn(pattern, rf"\g<1>{value}\g<2>", text)
        if not count:
            raise ValueError(f"Missing README count markers for {key}")
    return text


def main():
    check = "--check" in sys.argv
    inv = json.load(open(INV))
    fw = inv["firmwares"]
    verified, _unconfirmed = split_firmwares(fw)
    guide_count = len(list((pathlib.Path(ROOT) / "docs" / "models").glob("*/*/README.md")))

    rd = open(README).read()
    rd_new = sync_counts(rd, {"BUILDS": len(fw), "VERIFIED": len(verified), "GUIDES": guide_count})
    pb = open(PLAYBOOK).read()
    pb_new = replace_between(pb, *MARK, playbook_table(fw))
    tm = open(TESTED).read()
    tm_new = replace_between(tm, *MARK, tested_models_block(fw))
    tm_new = replace_between(tm_new, *MARK_DETAIL, tested_models_detail(fw, inv.get("capabilities", {})))

    changed = []
    if rd_new != rd:
        changed.append("README.md")
    if pb_new != pb:
        changed.append("docs/research/10-patched-firmware-playbook.md")
    if tm_new != tm:
        changed.append("docs/research/TESTED-MODELS.md")

    if check:
        if changed:
            print("OUT OF DATE:", ", ".join(changed))
            sys.exit(1)
        print("inventory tables up to date")
        return

    if changed:
        open(README, "w").write(rd_new)
        open(PLAYBOOK, "w").write(pb_new)
        open(TESTED, "w").write(tm_new)
        print("regenerated:", ", ".join(changed))
    else:
        print("no changes")

if __name__ == "__main__":
    main()
