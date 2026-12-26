# Minimal Exec Launcher (`fmtv-pipe` Reference Variant)

A concrete, minimal standalone executable launcher implementing the Lane 4
`fmtv-pipe` thin scene-pipe protocol.

## What it does

- Receives `init`, `state`, `key`, `event`, and `shutdown` newline-delimited JSON
  messages on `stdin`.
- Emits full 1920×1080 `FMTV2` scene draw commands (`gradient`, `rect`, `text`)
  on `stdout` for rendering by the `fmtv-pipe` presenter (`fmtv_pipe_host.hpp` +
  `fmtv/raster.c`).
- Supports `UP`/`DOWN` navigation, `LEFT`/`RIGHT` switching between Apps and
  Inputs, `OK` (`select`) to emit `app.launch` or `input.switch` actions, and
  `BACK` to emit `launcher.select` (`{"id": "default"}`) to swap live back to
  the built-in `alvidaa-ui`.

## Layout

```text
backends/directfb-launcher/launchers/minimal-exec/
├── launcher.json      # Manifest (renderer: "fmtv-pipe", minProtocol: 1)
├── bin/minimal-exec   # Executable scene-pipe launcher
└── README.md
```

## Installing via Homebrew

```sh
python3 tools/homebrew/homebrew.py install minimal-exec \
  --artifact backends/directfb-launcher/launchers/minimal-exec \
  --allow-any-arch --local-root /tmp/tv-root --execute
```

See [EXECUTABLE-LAUNCHER-LAYER.md](../../../../docs/launcher/EXECUTABLE-LAUNCHER-LAYER.md)
for the full `launcher.json` schema, `fmtv-pipe` message reference, and
`alvidaa-tvd.sock` IPC protocol.
