# alvidaa — C++ / DirectFB interface

This is an **offline-built native interface**, not the upstream Vue component.
The TV renderer, navigation, preferences, keyboard and layout are C/C++.
There is no browser, DOM, JavaScript UI worker or JavaScript-generated scene file.
The existing non-rendering supervision/policy transport remains separate.

`reference/` records the upstream design, including its MIT notice and device-art
notices. It is never shipped as executable UI code. `assets.cjs` is a **build-time**
converter for static images/fonts. See [the contract](PORT.md) and `sources.json`.
The JSON header has a recorded two-line initialization patch: the ARM compiler
caught a null value's uninitialized union being copied. Its original and patched
hashes are recorded; the library's license remains in its header.

## Run the software TV

```sh
node backends/directfb-launcher/emulator/cli.cjs --alvidaa --port 8778
```

Open the printed loopback URL. This viewer transports native-rendered pixels and
input; it does not implement the launcher layout. It uses the **same `shell.cpp`,
`presentation.cpp` and C raster** as the ARM candidate. The services and Plex app
are stand-ins, not ARM or MediaTek emulation. No TV connection is made.

- Arrows navigate; Enter selects; Escape/Backspace goes back; Home opens the dock.
- Home opens the favorites-only first screen when favorites exist. Down scrolls to the TV inputs and permanent Apps, TV settings and Home settings shortcuts together on the second screen; Down again focuses the shortcuts. Up reverses that navigation. With no favorites, the combined input and shortcut screen opens directly. Left/Right moves within each row; favorites page horizontally with six tiles at a time, and every available app can be pinned.
- App visibility/pinning, input naming and the on-screen keyboard are native.
- Home settings → App groups creates/renames groups with the native keyboard,
  edits membership, and deletes groups after confirmation. The entry is appended
  after the existing Home settings rows.
- Preferences live under `$XDG_STATE_HOME/alvidaa/native` (or
  `~/.local/state/alvidaa/native`); `--state DIR` selects a different private directory.
- Only Plex is connected to the emulator's app-session contract. Input switching
  and vendor settings deliberately report unavailable.
- The emulator checkpoints its native view into a private session directory before
  releasing the display process and restores it on app return. This is separate
  from durable preferences and carries no action authority. The firmware integration
  retains its controller in memory while releasing raster/graphics resources.
- Digits 1–9 select input slots; 0 focuses the first input. Browser transport and
  standard DirectFB digit symbols are wired; vendor digit delivery remains unverified.

Build prerequisites are `pkg-config`, FreeType/HarfBuzz dev headers, a C/C++
compiler, Go (stdlib only), and `rsvg-convert` (`librsvg`). The primary `Inter`
font is pinned in the repository; Noto Devanagari/Thai/CJK fallback fonts are
optional. No desktop toolkit or TV OS is required.

## Local app configuration

Groups use the existing `alvidaa_groups` preference: at most 32 groups, nonempty
trimmed names up to 80 UTF-8 bytes, and at most 128 saved app IDs per group.
New groups and memberships append; existing group/member order is retained.
The overlay displays each app once: the first group containing it claims it,
then unclaimed apps appear under Other apps. Empty groups remain editable but
are omitted from the overlay. Hidden apps can be members without becoming
visible. Removed catalog IDs remain saved and appear as unavailable membership
rows so they can be removed; toggling a member off removes all duplicate IDs.
Delete removes only the group, never apps or their visibility preferences.

Back cancels a name draft or delete confirmation without a preference write;
Home also abandons the draft. Back returns to the relevant parent row. Durable
changes survive restart. An ephemeral view checkpoint of a group editor returns
to the group list, intentionally discarding drafts/confirmation rather than
restoring a potentially stale group index. No second preference store is used.

Apps rows show **effective visibility**. Shown apps appear first in catalog
order, followed by hidden apps sorted by name without regard to capitalization.
Focus follows the selected app when its visibility changes. A nonempty `alvidaa_only_apps` list
matches IDs or case-insensitive names and overrides `alvidaa_hidden_apps`.
While active, visibility edits are blocked for both included and excluded apps;
Home settings → Only-list active → Clear is the explicit way to remove it.
Clearing applies the existing hidden list; it does not erase that list. The
schema uses an empty only-list to mean unrestricted, not “show none,” so native
per-entry only-list editing is deliberately unavailable. Pinning is independent.

Atomic preference failures before rename leave the model and original file
unchanged and keep editors open for retry. If rename succeeds but directory
sync fails, the new file/model are adopted and the UI reports **Settings saved;
restart durability uncertain**. This is not reported as a rollback or retried
implicitly. Host regressions in `app_groups_tests.cpp` exercise these boundaries
through the existing native settings workflow runner; they grant no device or
vendor write authority.

## Device boundary

`native_replacement.cpp`, compiled with `ALVIDAA_NATIVE_UI`, uses the native
presentation and local input. Normal modes reject broker-supplied `ui-*` actions. A native
Plex selection still consumes the owned gesture and enters the existing qualified
session/profile/policy flow. Catalog contents cannot grant device authority.

The former Node supervisor's navigation screenshot trial is retired. Use
`install-standalone.py trial` for attended TV checks, or the software emulator
for offline navigation.

## Import captured metadata offline

```sh
node backends/directfb-launcher/emulator/cli.cjs --alvidaa \
  --catalog /private/catalog.json --art-root /private/icons
```

The catalog contains `apps` and `inputs` (or `sources`) arrays. IDs/names can use
canonical `id`/`name` or captured `appId`/`appName`, `sourceId`/`rename` fields.
Optional `iconName` is a local PNG/JPEG basename under `--art-root`; `iconKey`
can reference an existing asset. Artwork import requires generated assets, not
`--assets`.

`catalog.cjs` only normalizes data and imports bounded local artwork. It never
loads the stock SDK, fetches URLs or grants launch authority. Imported inputs are
marked **SAVED**, do not trigger automatic switching, and are not live discovery.
Unknown signals are not reported as no-signal; locked catalog entries are rejected
before dispatch, in addition to the authoritative device policy gate.

The full native catalog is polled from the private state's `catalog.json`; a future
verified live provider can publish updates there without JavaScript UI rendering.
The CLI import itself is a startup snapshot, not an external-file watcher.

## Delivery evidence

See the [current port ledger](../../../docs/models/55A7KAU/V0000.09.09O.P1015/findings/141-directfb-port-ledger.md)
and [native-apps TV results](../../../docs/models/55A7KAU/V0000.09.09O.P1015/findings/144-native-apps-on-tv.md)
for the latest TV and host verification results on `candidate023`.

## App tile images

The native Apps grid and pinned row use the catalog's explicit `iconKey` first.
Otherwise they look for `app_<id>.rgba` in the asset pack, then a bundled
logo by known ID or exact normalized name. Missing artwork falls back to
the colored initial. These images require no bridge, HTTP requests or TV-side
image conversion.

To add a local PNG, put it in `launcher/icons/` and add a mapping to
[app-icons.json](app-icons.json). For example, the sideloaded Home Assistant
tile uses `app_tile_home-assistant` because its runtime ID is
`tile_home-assistant`. Use letters, digits, underscores and hyphens for the
ID (76 characters maximum). Rebuild the assets alongside the native UI.
To revert custom artwork, remove its mapping and rebuild into a clean directory.
