# Launcher Starter (DirectFB / SDL2 Executable Launcher Example)

Minimal MIT-licensed C++11 starter showing how to build a standalone Lane 4
executable launcher that talks to `alvidaa-supervisor` (or the offline emulator)
over `ALVIDAA_TVD_SOCK` (`/dev/shm/alvidaa-tvd.sock`) without touching vendor
APM or Model-RPC libraries.

## What it demonstrates

- **Single-header zero-dependency SDK:** includes
  [`sdk/alvidaa_tvd_client.hpp`](../../sdk/alvidaa_tvd_client.hpp) and compiles
  with plain `c++ -std=c++11`.
- **Protocol v1 handshake & readiness:** sends `hello`, queries `catalog.list`,
  `inputs.list`, and `launchers.list`, then emits `frame.ready` so
  `alvidaa-supervisor` marks first-frame readiness (preventing fallback to
  built-in `alvidaa-ui`).
- **Clean suspend/resume lifecycle:** listens for pushed `session.suspend` /
  `session.resume`, `input.changed`, `catalog.updated`, and `key.event`
  messages. On `session.suspend` for `launcher-swap`, `stock-settings`, or
  `shutdown`, it yields and exits cleanly so the incoming owner can acquire
  layer 1 without races.
- **Direct mode (`directfb` or `sdl2`):** add your own DirectFB (`dlopen` of
  `libdirectfb-1.4.so.0` using [`dfb_abi/include/directfb.h`](../../dfb_abi/include/directfb.h))
  or SDL2-VIDAA draw loop between `hello` and `frame.ready`.

## Host compile & smoke check

```sh
python3 backends/directfb-launcher/examples/launcher-starter/build.py \
  --cxx c++ --output /tmp/alvidaa-launcher-starter
```

## ARMv7 cross-build for a rooted TV

```sh
python3 backends/directfb-launcher/examples/launcher-starter/build.py \
  --arm-runtime firmware/arm-runtime
```

Stage the resulting directory into `/APPS/alvidaa/launchers/launcher-starter/`
(or install via `tools/homebrew/homebrew.py install launcher-starter --artifact ...`).
Select it live via `launcher.select` (`{"id": "launcher-starter"}`) or set
`"active_launcher": "launcher-starter"` in `alvidaa-prefs.json`.
