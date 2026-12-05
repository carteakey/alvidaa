# Doom on the Hisense 55A60QUV

Current status: **Doom loads from the Alvidaa shortcut using a locally hosted
WebAssembly build.** The TV does not need internet to download the game assets;
the host configured by `server/config.json` (`serverUrl`) must be on and serving
Alvidaa.

The Alvidaa `Doom` shortcut opens the relative path `/doomweb/`. The page,
WebAssembly binary, JavaScript, and shareware IWAD are served from
`launcher/doomweb/`. `server/config.json` stores both `serverUrl` and the
shortcut path. The server's old `/doom` URL redirects to `/doomweb/`.

## Controls

- Remote arrows: move through menus / steer.
- OK: confirm; press again in the title menu to start.
- Numeric remote button 7 (top row or keypad): fire. This replaces Doom's
  weapon-slot-7 key; the
  shareware IWAD used here has no weapon in that slot. A full Doom IWAD would
  normally use 7 to select weapon slot 7.
- Back: Escape in Doom menus.
- Home: return to Alvidaa; the home watcher is enabled.

The page was confirmed to initialize its WebAssembly runtime on the TV. The
physical remote's in-game input should be confirmed at the next on-TV session.
The browser build currently has no MIDI sound because no Timidity sound bank is
bundled; the game runs silently.

## Why this uses the browser

The native ARM build was prepared and installed as a diagnostic. On this exact
firmware, `/var/local` is mounted `noexec`; `/APPS` permits executing files, but
both `/dev/fb0` and `/dev/fb1` reject `mmap` with `Operation not permitted`, and
`read()` on `/dev/fb0` returns `ENODEV`. The native framebuffer game therefore
cannot draw through the available interface. No SELinux mode, system partition,
or firmware setting was changed.

## Build record

- TV: `55A60QUV`, firmware `V0000.09.60L.Q0623`, architecture `mtk9603`.
- DoomGeneric: upstream commit `e257a09527062bfb986b6e5e0780839b6cbd5b71`.
- Emscripten SDK: `3.1.64` (`emsdk` commit `708dcbcc9ee23bc7d2dad44fc90db377e38b771c`).
- IWAD: Debian `doom-wad-shareware` 1.9 shareware `doom1.wad`, SHA-256
  `1d7d43be501e67d927e415e0b8f3e29c3bf33075e859721816f652a526cac771`.
- `doomgeneric.wasm` SHA-256:
  `448c45a48ac8b64a9dcb541b3499f119314b4aea38448ef8fc4e254a9147f204`.
- `doomgeneric.js` SHA-256:
  `fbdc179deedb317dc0d4f760c336ad9bc4713aed0f0c22169dcad8fa5a46da5e`.
- `doomgeneric.data` SHA-256:
  `1d7d43be501e67d927e415e0b8f3e29c3bf33075e859721816f652a526cac771`.

The recipe script is `tools/build_doom_web.sh`. It expects `DOOMGENERIC_SRC`,
`EMSDK_DIR`, and `DOOM_WAD` to point to the pinned checkout, SDK, and shareware
WAD. Emscripten's SDL2 and SDL2_mixer ports are enabled; audio has no soundfont.

To recreate the build inputs, check out DoomGeneric at the commit above, check
out emsdk at `708dcbcc9ee23bc7d2dad44fc90db377e38b771c`, then run
`./emsdk install 3.1.64` and `./emsdk activate 3.1.64`. Obtain Debian's
`doom-wad-shareware_1.9.fixed-5_all.deb` from the non-free pool and extract
`usr/share/games/doom/doom1.wad` from its `data.tar.xz`.

## Root SSH helper installed during setup

The TV also has a temporary Dropbear session on port `2222`, using key-only
authentication and an IP filter configured for the current notebook in
`launcher/postinst`; other sources are dropped. It has no boot hook and will
not start after a TV reboot.
The notebook private key is
`/home/profgabriel/alvidaa/server/keys/tv_root_ed25519` (mode `0600`). The
authorized key is restricted to this notebook by the firewall; password auth
and port forwarding are disabled. Root shell access remains available while
the daemon is running. Runtime files are under
`/APPS/.alvidaa-doom`.

The IPK is a setup helper, not the browser game's runtime: it is stored at
`outputs/alvidaa-doom-55A60QUV.ipk` in the current Codex task folder. Removing
package `tv.vidaa.app.alvidaa.doom` with VIDAA Superwatch command 83 stops
Dropbear and removes its files/firewall rules. No installer page is left in the
TV-served launcher directory.
