# Executable Launcher Layer (Lane 4)

Lane 4 supports **pluggable executable launchers** alongside the built-in
`alvidaa-ui` binary. Instead of restricting launcher variants to compiled-in
C++ themes inside `alvidaa/shell.cpp`, `alvidaa-supervisor` discovers launcher
packages under `--launchers-dir` (default `/APPS/alvidaa/launchers/<id>/`),
exposes a versioned local IPC daemon socket (`alvidaa-tvd.sock`), performs
live swaps between launchers without disturbing stock `hisenseUI`, and
automatically falls back to the built-in `alvidaa-ui` if any third-party
launcher fails verification, crashes, or misses first-frame readiness.

All existing `alvidaa-ui` behavior, compiled-in themes (`alvidaa/themes/`),
`install-standalone.py` workflows, and reboot-safety invariants remain 100%
backward compatible.

## Architecture

```text
                       +------------------------------+
                       |      alvidaa-supervisor      |
                       |  (root: watchdog, takeover,  |
                       |   catalog, broker, fallback) |
                       +--------------+---------------+
                                      |
            +-------------------------+-------------------------+
            |                                                   |
   alvidaa-tvd.sock (JSON-RPC v1)                    Active UI Slot
   /dev/shm/alvidaa-tvd.sock                         (active_launcher)
            |                                                   |
            |                  +--------------------------------+------------------+
            |                  |                                |                  |
            |         id == "default"                 renderer: "directfb"   renderer: "fmtv-pipe"
            |         (built-in fallback)                  or "sdl2"               |
            |                  |                                |          +-------+-------+
            |          alvidaa-ui (UID 311)            External binary     | FmtvPipeHost  |
            |          (--replacement-fmtv-session)    (DirectFB / SDL2)   | (FMTV2 bridge)|
            |                                                   |          +-------+-------+
            +---------------------------------------------------+                  |
                                                                           stdin/stdout JSON
                                                                                   |
                                                                           External launcher
                                                                           (any language)
```

### Key components

| Path | Role |
| --- | --- |
| [`backends/directfb-launcher/supervisor/launchers.hpp`](../../backends/directfb-launcher/supervisor/launchers.hpp) | Launcher package registry, `launcher.json` validation, `never-touch.json` guard, SHA-256 verification, `active_launcher` persistence, and fallback state recorder |
| [`backends/directfb-launcher/launcher_protocol.hpp`](../../backends/directfb-launcher/launcher_protocol.hpp) | Versioned (`protocolVersion: 1`) newline-delimited JSON-RPC server over Unix domain socket (`alvidaa-tvd.sock`) |
| [`backends/directfb-launcher/sdk/alvidaa_tvd_client.hpp`](../../backends/directfb-launcher/sdk/alvidaa_tvd_client.hpp) | Zero-dependency single-header C++11 client SDK for third-party native launchers |
| [`backends/directfb-launcher/fmtv_pipe_host.hpp`](../../backends/directfb-launcher/fmtv_pipe_host.hpp) | Reusable `fmtv-pipe` JSON scene-to-`FMTV2` compiler and child process host |
| [`backends/directfb-launcher/fmtv_pipe_presenter.cpp`](../../backends/directfb-launcher/fmtv_pipe_presenter.cpp) | Standalone FMTV2 GLES3/DirectFB presenter binary for `fmtv-pipe` executables |
| [`backends/directfb-launcher/examples/launcher-starter/`](../../backends/directfb-launcher/examples/launcher-starter/README.md) | Reference standalone `directfb`/`sdl2` launcher using `alvidaa_tvd_client.hpp` |
| [`backends/directfb-launcher/launchers/minimal-exec/`](../../backends/directfb-launcher/launchers/minimal-exec/README.md) | Working `fmtv-pipe` reference executable launcher variant |
| [`backends/directfb-launcher/emulator/tvd-socket.cjs`](../../backends/directfb-launcher/emulator/tvd-socket.cjs) | Offline emulator `alvidaa-tvd.sock` server and `fmtv-pipe` host parity |
| [`tools/homebrew/homebrew.py`](../../tools/homebrew/homebrew.py) | Homebrew `kind: "launcher"` packaging, SHA-256 verification, drift check, and teardown |

## Launcher package layout & `launcher.json` schema

Parallel to sideloaded native apps (`/APPS/alvidaa/apps/<id>/app.json`), each
executable launcher lives in its own directory under `--launchers-dir`
(default `<parent-of-installDir>/launchers`, canonically
`/APPS/alvidaa/launchers/<id>/`):

```json
{
  "schema": 1,
  "id": "minimal-exec",
  "name": "Minimal Exec Launcher",
  "description": "Lightweight standalone executable launcher rendered via fmtv-pipe",
  "exec": "bin/minimal-exec",
  "renderer": "fmtv-pipe",
  "minProtocol": 1,
  "sha256": "<optional 64-char lowercase hex digest of exec>",
  "args": []
}
```

### Validation rules (fail-closed)

- `id`: `^[a-z0-9][a-z0-9_-]{0,47}$`, must match the directory name. `"default"`
  and `"builtin"` are reserved for the built-in `alvidaa-ui` executable.
- `name`: non-empty printable UTF-8 string, max 64 bytes.
- `exec`: relative path only (no leading `/`, no `..`, no backslashes or
  control characters), must resolve via `realpath` strictly inside the launcher
  directory, must be a single-link regular executable file not world-writable,
  and must not match any rule in
  [`tools/launcher-host/never-touch.json`](../../tools/launcher-host/never-touch.json).
- `renderer`: `"directfb"`, `"sdl2"`, or `"fmtv-pipe"`.
- `minProtocol`: integer `>= 1` and `<= 1` (the current protocol version).
- `sha256`: optional 64-character lowercase hex digest; when present, the
  supervisor hashes `exec` before listing or spawning and rejects any mismatch.
- `args`: optional array of up to 32 printable strings (max 256 bytes each).
- `description`: optional printable UTF-8 string (max 256 bytes).

### Active launcher persistence

The selected launcher ID is stored under `"active_launcher"` inside
`<state-dir>/alvidaa-prefs.json` (preserving all existing `alvidaa-ui`
preferences). When `"active_launcher"` is absent, empty, or `"default"`,
`alvidaa-supervisor` spawns the built-in `--ui` binary (`alvidaa-ui`) with its
exact existing FD 0..10 layout.

## TV Runtime IPC Protocol (`alvidaa-tvd.sock`, v1)

`alvidaa-supervisor` binds a local Unix domain stream socket at
`<runtime-dir>/alvidaa-tvd.sock` (default `/dev/shm/alvidaa-tvd.sock`,
overridable via `--tvd-socket <path>` for host tests) and passes the path to
every spawned launcher via the `ALVIDAA_TVD_SOCK` environment variable (along
with `ALVIDAA_LAUNCHER_ID`, `ALVIDAA_LAUNCHER_RENDERER`, and
`ALVIDAA_LAUNCHER_PROTOCOL=1`).

The offline emulator (`emulator/tv.cjs` + `emulator/tvd-socket.cjs`) speaks
the exact same protocol.

### Framing

Newline-delimited JSON-RPC 2.0 objects (`\n`-terminated, max 64 KiB per line):

- Request: `{"jsonrpc":"2.0","id":1,"method":"catalog.list","params":{}}`
- Reply: `{"jsonrpc":"2.0","id":1,"result":{"apps":[...],"revision":1}}`
- Error: `{"jsonrpc":"2.0","id":1,"error":{"code":-32005,"message":"..."}}`
- Pushed event (server → clients, no `id`):
  `{"jsonrpc":"2.0","event":"input.changed","params":{"inputId":"sim-hdmi1","connected":true}}`

### Queries

| Method | Params | Result |
| --- | --- | --- |
| `hello` | `{launcherId?, renderer?, protocolVersion?, firstFrame?}` | `{protocolVersion: 1, minProtocol: 1, server: "alvidaa-tvd", mode, activeLauncher, capabilities}` |
| `frame.ready` | `{revision?}` | `{ok: true}` — signals first-frame readiness for non-default launchers |
| `catalog.list` | `{}` | `{apps: [...], revision}` |
| `inputs.list` | `{}` | `{inputs: [...], activeInput}` |
| `settings.get` | `{key?}` | `{settings: {...}}` (plus `key`/`value` when `key` is provided) |
| `launchers.list` | `{}` | `{active, launchers: [{id, name, renderer, minProtocol, builtin, active, ...}]}` |

### Actions

| Method | Params | Effect |
| --- | --- | --- |
| `app.launch` | `{appId}` | Broadcasts `session.suspend` (`reason: "app-launch"`) and dispatches launch |
| `input.switch` | `{inputId}` | Switches active input and broadcasts `input.changed` |
| `settings.set` | `{key, value}` | Atomically persists setting in `alvidaa-prefs.json` |
| `settings.open_stock` | `{}` | Broadcasts `session.suspend` (`reason: "stock-settings"`) and hands off to stock TV Settings |
| `launcher.select` | `{id}` | Validates target manifest/SHA-256, persists `active_launcher`, broadcasts `session.suspend` (`reason: "launcher-swap"`), and triggers a live swap by `alvidaa-supervisor` |

### Pushed events

- `input.changed`: `{inputId, connected}`
- `catalog.updated`: `{appsCount, inputsCount, revision}`
- `session.suspend`: `{reason: "app-launch"|"launcher-swap"|"stock-settings"|"shutdown", ...}`
- `session.resume`: `{reason: "app-return"|"focus-gained"|"startup", ...}`
- `key.event`: `{key, action, code?}`

## Rendering modes

### 1. Direct mode (`renderer: "directfb" | "sdl2"`)

The launcher executable owns its own DirectFB or SDL2-VIDAA surface directly
and communicates with the TV runtime through `ALVIDAA_TVD_SOCK` (for example
using the single-header C++11 SDK
[`sdk/alvidaa_tvd_client.hpp`](../../backends/directfb-launcher/sdk/alvidaa_tvd_client.hpp)).

Lifecycle contract:
1. Connect to `ALVIDAA_TVD_SOCK` and call `hello`.
2. Initialize graphics, draw the first frame, and call `frame.ready` (or pass
   `"firstFrame": true` to `hello`) before `--first-frame-timeout-ms` expires.
3. On `session.suspend`, release graphics surfaces cleanly (and exit cleanly on
   `reason: "launcher-swap"`, `"stock-settings"`, or `"shutdown"`).

See [`examples/launcher-starter/README.md`](../../backends/directfb-launcher/examples/launcher-starter/README.md)
for a complete working starter.

### 2. Thin scene-pipe mode (`renderer: "fmtv-pipe"`)

The launcher executable writes no DirectFB, EGL, or SDL2 code and can be
written in any language. The supervisor (via `fmtv_pipe_host.hpp`, or an
external `--pipe-presenter` binary built from `fmtv_pipe_presenter.cpp` linked
against `fmtv/raster.c` + `fmtv/gl_raster.c`) owns the 1920×1080 FMTV2
presentation surface and exchanges newline-delimited JSON over `stdin`/`stdout`:

- **Host → Launcher (`stdin`):**
  - `{"type":"init","protocolVersion":1,"width":1920,"height":1080,"launcherId":"...","catalog":{...},"inputs":[...],"launchers":[...],"settings":{...}}`
  - `{"type":"state","catalog":{...},"inputs":[...],"launchers":[...],"settings":{...}}`
  - `{"type":"key","key":"up|down|left|right|select|back|home","action":"tap|press|release"}`
  - `{"type":"event","event":"input.changed|catalog.updated|session.suspend|session.resume","params":{...}}`
  - `{"type":"shutdown"}`
- **Launcher → Host (`stdout`):**
  - `{"type":"frame","revision":1,"commands":[...]}` where each command is one of:
    - `{"op":"rect","x":...,"y":...,"w":...,"h":...,"color":"#AARRGGBB","r":0}`
    - `{"op":"gradient","x":...,"y":...,"w":...,"h":...,"top":"#AARRGGBB","bottom":"#AARRGGBB","r":0}`
    - `{"op":"text","text":"...","x":...,"y":...,"w":...,"size":28,"weight":500,"color":"#AARRGGBB","align":"left|center|right"}`
    - `{"op":"image","key":"wallpaper_fjord","x":...,"y":...,"w":...,"h":...,"tint":0}`
  - `{"type":"action","method":"app.launch|input.switch|settings.set|settings.open_stock|launcher.select","params":{...}}`

The host validates and compiles each `frame` into the exact binary `FMTV2`
command stream consumed by `fmtv_raster_draw()`.

## Automatic crash & first-frame fallback

To guarantee the TV is never left on a black screen:

1. If a non-default launcher fails manifest validation or SHA-256 verification
   at startup, crashes, emits invalid `fmtv-pipe` frames, or fails to report
   first-frame readiness within `--first-frame-timeout-ms`, `alvidaa-supervisor`
   immediately stops the failed process.
2. It writes a structured diagnostic record to both
   `<boot-state>/launcher-fallback.json` and `<runtime-dir>/launcher-fallback.json`
   with `bootId`, `failedLauncher`, `reason`, `fallbackTo: "default"`, and `tMs`,
   and emits a `launcher-fallback` log event.
3. It resets `"active_launcher"` in `alvidaa-prefs.json` to `"default"` and
   immediately spawns the built-in `alvidaa-ui` **in place** — without touching
   stock `hisenseUI` and without triggering a reboot (even on
   `restoreStrategy: "reboot"` profiles such as MTK9655).
4. If the built-in `alvidaa-ui` itself later fails, the existing supervisor
   safety policy applies unchanged (up to 3 in-place restarts before restoring
   stock `hisenseUI` on MTK9602, or boot-scoped fallback on MTK9655).

## Migration from compiled-in themes

Compiled-in themes (`backends/directfb-launcher/alvidaa/themes/*.hpp`,
controlled by `alvidaa_theme`) remain supported inside the built-in `"default"`
`alvidaa-ui` binary with zero breaking changes.

- **Stay on compiled-in themes** when you only want to reskin `alvidaa-ui`'s
  existing `Dock` + `Shortcuts` layout inside the default binary.
- **Move to `fmtv-pipe`** when you want a completely custom Home navigation
  model, widget layout, or language while reusing Lane 4's FMTV2 GPU text/shape
  renderer.
- **Move to `directfb` / `sdl2`** when you want full custom rendering
  (arbitrary GLES3 shaders, SDL2 widgets, external shells such as `veretOS`)
  backed by `alvidaa-tvd.sock` and `sdk/alvidaa_tvd_client.hpp`.
