#!/usr/bin/env python3
"""Render the firmware inventory (docs/research/inventory.json) into the human tables.

Updates, between generated markers:
  - README.md:                              build, verified-build and guide counts
  - docs/research/10-patched-firmware-playbook.md:       the generation status table
  - docs/research/TESTED-MODELS.md:         the verified and unconfirmed matrices
                                            + the per-unit status detail
  - CONTRIBUTORS.md:                        one row per person credited in a
                                            build's `tested_by` and the builds
                                            that credit them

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
CONTRIB = os.path.join(ROOT, "CONTRIBUTORS.md")

MARK = ("<!-- INVENTORY:START -->", "<!-- INVENTORY:END -->")
MARK_DETAIL = ("<!-- INVENTORY_DETAIL:START -->", "<!-- INVENTORY_DETAIL:END -->")
MARK_CONTRIB = ("<!-- CONTRIBUTORS:START -->", "<!-- CONTRIBUTORS:END -->")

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

GITHUB_PROFILE = re.compile(r"^https?://(?:www\.)?github\.com/([^/?#]+)/?$", re.IGNORECASE)
REDDIT_PROFILE = re.compile(r"^https?://(?:www\.)?reddit\.com/(?:user|u)/([^/?#]+)/?$", re.IGNORECASE)


def profile_url(kind, handle):
    host = "github.com" if kind == "github" else "reddit.com/user"
    return f"https://{host}/{handle}"


def bare_handle(raw):
    """Strip the spelling prefixes, so `gh:user`, `u/user`, `@user` and `user`
    all yield the same handle."""
    handle = str(raw).strip()
    for prefix in ("gh:", "github:", "reddit:", "u/", "@"):
        if handle.lower().startswith(prefix):
            handle = handle[len(prefix):].strip()
    return handle


def parse_contributor(u):
    """One `tested_by` entry as (identity, markdown label).

    The identity is the dedupe key, so the spellings the inventory skill allows
    collapse to one person: ("github", handle) for `@user`, `gh:user`,
    `github:user`, {"github": "user"} and a github profile URL; ("reddit",
    handle) for `reddit:user`, `u/user`, {"reddit": "user"} and a reddit profile
    URL. Handles are case-insensitive, so `@Kingpandacc` and `gh:kingpandacc`
    are the same credit. An entry with no profile handle is anonymous, so its
    label is the identity and every `{"name": "unit owner"}` row credits the same
    unnamed owner.
    """
    if isinstance(u, dict):
        name = str(u.get("name") or "").strip()
        url = str(u.get("url") or "").strip()
        for kind in ("github", "reddit"):
            handle = bare_handle(u.get(kind) or "")
            if not handle:
                continue
            label = name or ("@" if kind == "github" else "u/") + handle
            return (kind, handle.lower()), f"[{esc(label)}]({url or profile_url(kind, handle)})"
        for kind, pattern in (("github", GITHUB_PROFILE), ("reddit", REDDIT_PROFILE)):
            match = pattern.match(url)
            if match:
                handle = match.group(1)
                label = name or ("@" if kind == "github" else "u/") + handle
                return (kind, handle.lower()), f"[{esc(label)}]({url})"
        if name.startswith(("@", "u/", "gh:", "github:", "reddit:")):
            # a profile spelling parked in "name": the handle is the identity
            return parse_contributor(name)
        if name:
            # a bare name, or a name with a link that is not a profile: the
            # label is all the identity there is, so identical labels merge
            return ("name", name.lower()), f"[{esc(name)}]({url})" if url else esc(name)
        if url:
            return ("url", url.rstrip("/").lower()), esc(url)
        return None, ""

    s = str(u).strip()
    if s.startswith(("gh:", "github:")):
        handle = bare_handle(s)
        return ("github", handle.lower()), f"[@{esc(handle)}]({profile_url('github', handle)})"
    if s.startswith(("reddit:", "u/")):
        handle = bare_handle(s)
        return ("reddit", handle.lower()), f"[u/{esc(handle)}]({profile_url('reddit', handle)})"
    if s.startswith("@"):
        handle = bare_handle(s)
        return ("github", handle.lower()), f"[@{esc(handle)}]({profile_url('github', handle)})"
    for kind, pattern in (("github", GITHUB_PROFILE), ("reddit", REDDIT_PROFILE)):
        match = pattern.match(s)
        if match:
            handle = match.group(1)
            prefix = "@" if kind == "github" else "u/"
            return (kind, handle.lower()), f"[{prefix}{esc(handle)}]({profile_url(kind, handle)})"
    if s.startswith(("http://", "https://")):
        return ("url", s.rstrip("/").lower()), f"[{esc(s)}]({s})"
    return ("github", s.lower()), f"@{esc(s)}"


def format_contributor(u):
    return parse_contributor(u)[1]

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


CONTRIB_COLS = "| Reporter | Reports | Builds |"
CONTRIB_SEP = "| --- | --- | --- |"


ANONYMOUS_IDENTITIES = ("name", "url")


def preferred_label(labels):
    """The label to show for one person, from {label: times it was used}.

    Most-used wins, so a person is rendered the way most of their reports spell
    them; an unlinked label beats a linked one, then the shortest, then the
    alphabetically first. That keeps the choice independent of row order.
    """
    return min(labels.items(), key=lambda item: (-item[1], "](" in item[0], len(item[0]), item[0]))[0]


def contributors(fw):
    """Group rows by reporter: [(identity, label, rows)], most reports first.

    Every reporter's builds are listed by model and firmware, and anonymous
    placeholders (`{"name": "unit owner"}`, or a bare link with no name) rank
    after every named reporter. Ties sort on the label and then the identity, so
    the order depends only on the inventory content and never on dict, set or
    row iteration order.
    """
    people = {}
    for row in fw:
        credited = set()
        for entry in row.get("tested_by") or []:
            identity, label = parse_contributor(entry)
            if identity is None or identity in credited:
                continue
            credited.add(identity)
            person = people.setdefault(identity, {"labels": {}, "rows": []})
            person["labels"][label] = person["labels"].get(label, 0) + 1
            person["rows"].append(row)
    people = {identity: (preferred_label(person["labels"]),
                         sorted(person["rows"], key=lambda row: (row["model"], row["id"])))
              for identity, person in people.items()}

    def rank(item):
        identity, (label, rows) = item
        return (identity[0] in ANONYMOUS_IDENTITIES, -len(rows), label.lower(), identity)

    return [(identity, label, rows) for identity, (label, rows) in sorted(people.items(), key=rank)]


def contributors_block(fw):
    """The model reporters table for CONTRIBUTORS.md, generated from `tested_by`."""
    people = contributors(fw)
    rows = [f"| {label} | {len(builds)} | " +
            "; ".join(f"{esc(row['model'])} — {esc(row['id'])}" for row in builds) + " |"
            for _identity, label, builds in people]
    count = f"{len(people)} reporter{'' if len(people) == 1 else 's'}"
    return "\n".join([f"**{count}.**", "", CONTRIB_COLS, CONTRIB_SEP] + rows)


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

def replace_between(text, start, end, new, doc="this file"):
    try:
        s = text.index(start)
        e = text.index(end)
    except ValueError:
        raise SystemExit(f"{doc} is missing the {start} / {end} markers")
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
    cr = open(CONTRIB).read()
    cr_new = replace_between(cr, *MARK_CONTRIB, contributors_block(fw), "CONTRIBUTORS.md")

    changed = []
    if rd_new != rd:
        changed.append("README.md")
    if pb_new != pb:
        changed.append("docs/research/10-patched-firmware-playbook.md")
    if tm_new != tm:
        changed.append("docs/research/TESTED-MODELS.md")
    if cr_new != cr:
        changed.append("CONTRIBUTORS.md")

    if check:
        if changed:
            print("OUT OF DATE:", ", ".join(changed))
            sys.exit(1)
        print("inventory tables and contributor list up to date")
        return

    if changed:
        open(README, "w").write(rd_new)
        open(PLAYBOOK, "w").write(pb_new)
        open(TESTED, "w").write(tm_new)
        open(CONTRIB, "w").write(cr_new)
        print("regenerated:", ", ".join(changed))
    else:
        print("no changes")

if __name__ == "__main__":
    main()
