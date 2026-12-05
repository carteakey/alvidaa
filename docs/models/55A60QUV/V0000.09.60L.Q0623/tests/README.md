# Tests and diagnostics — 55A6NV / 55A60QUV

This folder collects model-specific test material and diagnostic snapshots for
Hisense 55A6NV / platform model 55A60QUV, firmware
`V0000.09.60L.Q0623`.

## Layout

- [`diagnostics/launcher/`](./diagnostics/launcher/) contains the former
  `launcher/diag-*` pages and their companion JavaScript modules. The module
  source files are archived here. The live Alvidaa server serves only
  `launcher/`, so these archived pages do not open from the server under their
  new path unless a dedicated, restricted route is added.
- [`diagnostics/tools/`](./diagnostics/tools/) contains the host-side status
  check and server watcher.
- [`legacy/`](./legacy/) contains translated notes about older traversal and
  root-hook experiments. They are historical records, not current procedures;
  the legacy installer payload is intentionally excluded from this report.
- [`results/`](./results/) contains a dated snapshot of the diagnostic report
  and the earlier Lane 1 verification output.

Some diagnostic pages only read state; others stage temporary FaaS modules,
write probe files, or invoke package operations. Review a page and its paired
module before running it. Do not copy them back into the served `launcher/`
directory and open them without reviewing their actions. The model-specific Lane 2 evidence is in
[`findings/06-lane2-root-ssh.md`](../findings/06-lane2-root-ssh.md). Its
build and installer artifacts are not part of this model report.
The archived `diag-superwatch-82-83.html` page refers to a companion
`diag-sw82-83.js` that was not present in the workspace; treat that probe as
incomplete.

## Why this is `tests/`, not `source/`

The repository uses `source/` for sanitized notes or materials derived from
upstream/vendor code. These files are locally authored probes, test helpers,
and their outputs, so `tests/` describes them more accurately. The model's
conclusions and measured outcomes stay in `findings/`.

The live server still appends to `server/probe-report.json`; it remains at that
path so `/api/probe` continues to work. The copy in `results/` is the archived
snapshot. The session transcript and deployable packages were not moved here.
