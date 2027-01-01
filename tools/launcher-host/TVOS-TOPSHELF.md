# tvos-topshelf — the tvOS Top Shelf Home (lane 3)

An original, tvOS-inspired Home for VIDAA. It replaces only the `/Launcher`
component of the pinned stock bundle, like every lane-3 variant; the vendor
shell, remote handling and TV Settings stay in charge. No Apple artwork,
logos, fonts or trademarks are in the repository; the private art pack (below)
holds the apps' own logos and pictures.

| Part | File |
| --- | --- |
| component | `native-tvos-topshelf.js` (single file, ES5) |
| builder | `build-native-tvos-topshelf.cjs` (pinned stock sha256; inlines the art pack when present) |
| art tool | `topshelf-art.cjs` (host-side, macOS `sips` + `curl`) |
| light and shadow | `topshelf-glass.cjs` (scrim, dock glass, logo shade, glare, tile shadow and the Control Centre icons as small PNGs, computed at build time) |
| font | `fonts/` (Inter Display, SIL OFL 1.1, inlined) |
| tests | `native-tvos-topshelf.test.cjs` (stub SDK) |
| parts | `native-platform.js` + `native-tvos-topshelf.js` + `native-entry.js` |

## Layout (1920×1080 base)

- **Grid**: every app (pinned ones first, then by name; the owner's order
  from the hold-OK menu wins) as a 250×150 (5:3) tile, six per row, 50 px
  apart, with Settings as the last tile. Corners are 8% of the width. The
  focused tile grows 1.2× around its centre over a deep shadow with a soft
  glare (240 ms); the one it left shrinks back. Below the top row its name
  shows under it. Navigation is vertical: DOWN scrolls the page (380 ms) so
  the focused row sits at y=333 with the row above in view.
- **Top shelf**: with the focus on the top row, the focused app's picture
  (`art`, 1920×832, drawn 1:1) fills the screen down to the dock. Changing app
  cross-fades (520 ms, soft at both ends). The shelf is not selectable. An app the pack does not
  know shows its vendor banner instead (`promotionalPic`, painted from
  `https://*.vidaahub.com`, enlarged 2.7×, its middle 39%); that layer is
  recreated when the network comes up and every 15 s for two minutes, because
  the engine does not retry a fetch that failed at boot.
- **Dock**: a glass sheet (1836×225 at 42,783, radius 46) behind the top row.
  The engine has no cheap live blur, so the glass paints the pack's blurred
  copy of the picture (`bg`), lined up with the screen, under a baked sheet of
  glass: a thin grey body, a sheen and a rim. The scrim stays light, so the picture carries on around
  the dock. The dock scrolls with the top row.
- **Lower rows**: no picture and no blur. The tiles sit on a plain surface, dark
  or light with the appearance; the dock turns to clear glass. Settings opened
  from there is plain too, and the Control Centre is plain grey.
- **Status pill**: the time and the Control Centre button, top right, with the
  shelf (24 h in Settings). UP from the top row reaches the button. The TV's
  engine knows one fixed offset per zone; for Europe/Dublin it is the summer
  one, so the Home takes the hour off in winter. Other zones with summer time
  still follow the engine, so they can be an hour out for part of the year.
- **Control Centre**: a frosted panel under the pill; the screen behind it
  stays as it is. INFO or the button opens the tiles; the input (SOURCE) key or
  the vendor's `focusArea=input` route opens its list of inputs at once. BACK
  goes from a list to the tiles, then closes. Every call is the one the TV's own
  Settings app makes (read in its bundle on this firmware):

  | Tile | Call |
  | --- | --- |
  | Power Off | action `kilby.action.system.switch.off.tv` `["2"]`, the one its Power Off Timer uses |
  | Wi-Fi / Ethernet | the TV's Network Connection page (`MenuTree_NET_0101`) |
  | Screen Off | `kilby.sl2.i32.system.audio.only` = 1; any key sets it back to 0 |
  | Input | the list of inputs; OK switches |
  | Sleep Timer | `kilby.sl2.i32.timerfunctions.hotelmode.sleep.timer` in minutes (Off, 15, 30, 60, 90, 120) |
  | small: mute | `kilby.sl2.i32.sound.main.mute` |
  | small: Accessibility, Home Settings, TV Settings | `MenuTree_ACC_0700_01`, this Home's Settings, the TV's Settings |

  The icons are our own drawings, computed by `topshelf-glass.cjs`. Checked on
  the 43Q7QE on 2027-01-01: sleep timer, mute and screen off (set, read back,
  restored) and the settings pages. **Power Off was not tried there.**
- **Appearance**: no wallpapers. Auto (light 07:00–19:00 on the TV's clock,
  dark otherwise), Dark or Light; the surface, the grid labels, the clock
  pill (off the shelf art), the Control Centre, Settings and the app menu
  follow it. The shelf art is the same in both.
- **Settings**: over the blurred picture, the gear and a line about the
  focused row on the left, the rows on the right: TV Settings (vendor),
  Appearance, Top Shelf pictures, Apple-style icons, Live artwork, Artwork region (with a key),
  Clock, Refresh, About.

## Live artwork (TMDB)

Off until the owner enters a TMDB key. With one, the top shelf shows what is
popular right now in the focused app, full screen, with the title's own logo
(or its name, when TMDB has no PNG logo in English), and turns to the next title every 12 seconds while the focus rests on the
top row. Apps TMDB has no catalogue for (YouTube, Spotify, the TV's own) keep
the baked picture, and so does every app when a list or picture does not load.

1. Make a free account at [themoviedb.org](https://www.themoviedb.org), then
   Settings → API, and ask for a key.
2. On the TV: Settings → Live artwork. Enter the **API Key** (32 characters,
   0–9 and a–f; not the long read access token) with the arrows, or its digits
   with the number keys. Save tries it against TMDB first: only a key that
   works is kept. Remove forgets it and the saved lists.

- **The title's corner**: bottom left, top left or bottom right, whichever part
  of the picture has the least in it (detail, skin tones, glare); bottom left
  wins a close call. The engine cannot read pixels, so the Home reads a 300 px
  copy of the picture (`w300`, about 10–25 KB, once per title and start) as
  bytes and takes the mean colour and detail of each 8×8 block of the JPEG. When
  that fails the title stays bottom left.
- Lists are asked of `api.themoviedb.org` only, from one function: the provider
  lists of the region, then the most popular series and films per app and the
  logo of each title, once a day (a failed read is tried again after 30 minutes). Pictures come from
  `image.tmdb.org`. Without a key nothing is requested.
- The region is IE when an RTÉ or Virgin Media app is installed, GB with BBC
  iPlayer or ITV, else US; Artwork region changes it.
- **The key is stored in plain text** in the launcher's storage on the TV, and
  sent in the address of each request (TMDB's v3 scheme, over https). Anyone
  with root on the TV can read it.
- This product uses the TMDB API but is not endorsed or certified by TMDB. The
  same line is on the key pad and in About. TMDB's free key is for
  non-commercial use.

## Motion

One render per key press; the engine's own CSS transitions do the rest, on its
render thread. Measured on the 43Q7QE with the engine's counters
(`h5vcc.cVal`, `Renderer.Rasterize.AnimationsInterval`) on 2027-01-01:

| Move | before (a render per frame) | now |
| --- | --- | --- |
| top row → second row | 6 frames, 39–97 ms each | 21–23 frames, 17–19 ms each |
| second row → third row | 10 frames, ~30 ms each | 23–24 frames, 16 ms each |

What made the difference, for whoever edits the render function:

- **Key every layer and keep it mounted** (opacity 0 when hidden). An unkeyed
  layer that comes or goes shifts its neighbours, and Vue then rebuilds them:
  the whole page was rebuilt twice per move, and its pictures decoded again.
- **Move only transform, opacity and colour.**
- **Cross-fade over a solid picture.** The shelf keeps the pictures of a move
  in a pile (`syncSlide`): the new one fades in on top, going back fades out
  what lies above, and a covered picture is taken away only when the fade over
  it has ended. Fading two at once, dropping the lower one early or changing
  the order of half-faded layers lets the plain surface through: a flash.
- **Give a big picture a keeper.** When any style of a layer changes, the engine
  lets go of its background picture and takes it up again. `SystemUI`'s picture
  cache is 32 MB and the shelf's pictures take about 70 (8.3 MB each at
  1920×1080), so a picture nothing else holds is thrown away at once and
  decoded again: 7 to 9 reloads and 330–500 ms of empty layer per move to
  Disney+, Apple TV or NOW (`Count.UIMainWebModule.ImageCache.Resource.Loading`).
  Staying mounted is not enough. A hidden 1 px dot with the same picture, whose
  own style never changes, holds it. With it, ten moves along the top row reloaded
  nothing. The next title is only fetched once the focus has rested, not during
  a fade.
- **Draw what moves from pictures.** Many-stop gradients, blurred
  shadows and rounded `overflow: hidden` clips take a slow path in the engine
  on every frame. Baking the first two and dropping the clips took a frame
  from ~31 ms to ~20 ms; fewer full-screen sheets took the rest.
- CSS attribute selectors do not work in this engine; `@font-face` with a data
  URI does, the `FontFace` API does not exist.

## Art pack

The TV's icons are 128–154 px squares and its banners 1848×296; the vendor CDN
has nothing larger. `topshelf-art.cjs` makes a private pack
(`firmware/topshelf-art.json`, gitignored, ~6 MB for 19 apps) from sharper
sources where there are any. This computer fetches them; the TV never does
(live artwork, above, is separate).

- **tile** 500×300: the icon the App Store shows today, read from the app's page
  there (`store`, its App Store number; Irish store), full height in its own
  proportions, its background carried on to both sides (Apple publishes only
  the square icon, not the wide one of tvOS). Else the 1024 px App Store icon, else the TV's icon sized on its logo
  (enlarged at most 3×, which is 1.8× on screen) and sharpened.
- **apple** 500×300, for four of the TV's own apps: Safari for the browser,
  Photos for Art Gallery (both from the App Store's pages), Apple's App Store
  for APP STORE (from this Mac's own copy) and tvOS's Computers for Media
  (drawn by the tool: Apple only shows it 102 px wide). Settings → Apple-style
  icons (on by default, `topshelf_apple_icons`) switches back to the TV's own.
  The Settings tile is this Mac's System Settings icon.
- **art** 1920×832: a crop of the app's own 1920×1080 tvOS App Store picture
  (enlarged 1–1.5×), else the vendor banner at its most detailed part
  (enlarged 2.8×, resampled and sharpened), else sheets of light in the app's
  colour with its logo.
- **bg** 640×360: the blurred picture.

The sources and crops are the `CURATED` table in the tool. Re-run the
tool and build again to follow a redesigned icon. The other pictures are pinned by URL: they do not change by themselves, and one that disappears falls
back to the banner. To add an app, add a row. The logos and pictures belong to
their owners: the pack is for the owner's own TV, never commit or publish it.
A pack made before 2027-01-01 is refused by the builder: re-run the tool.

```sh
# the Home writes its app list to its own storage (topshelf_apps); the tool
# reads it over the root lane, fetches the art, then the next build inlines it
node tools/launcher-host/topshelf-art.cjs --host <tv> --port 2222 --key <key>
node tools/launcher-host/native-install.cjs install tvos-topshelf --model 65a85qevs \
  --host <tv> --port 2222 --key <key> --no-watcher
```

Without a pack the Home still works: the vendor icon is drawn at no more than
134 px on a field of its own edge colour. `ALVIDAA_TOPSHELF_ART=none` builds
without one. Re-run the tool after installing new apps.

## Remote

| Key | Effect |
| --- | --- |
| arrows | walk the grid (vertical scroll); UP on the top row goes to the Control Centre button |
| OK | open the app / tile; on an app the launch happens on key-up |
| hold OK (1.3 s) | app menu: move left/right, uninstall (asks first), reset the order |
| BACK | Control Centre / Settings → Home; lower rows → top row; on the top row it is the vendor's |
| SOURCE | Control Centre, at the inputs |
| INFO | Control Centre |
| MENU | Settings |
| 0–9 | type on the key pad of Live artwork; the TV's everywhere else |
| ALLAPP | jump into the grid below the top row |
| HOME, LAUNCHER, KEYPAD_INPUT, transport keys | never consumed |

Preferences: `topshelf_app_order`, `topshelf_appearance`, `topshelf_clock24`,
`topshelf_banners`, `topshelf_region`, `topshelf_tmdb_key` (the key) and
`topshelf_live` (the saved lists); `topshelf_apps` is the list exported for the art tool.

## Status on the 43Q7QE (65A85QEVS profile, V0000.09.60A.Q0602)

Installed with `install tvos-topshelf --force --no-watcher` on 2026-12-31;
installer verify passed; checked after the switch and after cold boots
(banner arrives on its own once the network is up). Driven through the IR
receiver evdev lane: arrows, OK/ENTER, hold OK, BACK, HOME, INFO (Control
Centre open/navigate/close, input switch to the tuner), the shelf focus, an
app launch with return. The physical SOURCE key's own code was not injected
(the route path is unit-tested). The owner accepted the UI on 2026-12-31, so
`variants.json` lists it as verified on 65A85QEVS / V0000.09.60A.Q0602 and
that build installs without `--force`; every other build still needs it.

The six-per-row layout, the engine-run motion, the font, the new Settings and
Control Centre and live artwork were installed on 2027-01-01. Installer verify
passed; the top row, the lower rows, Settings, the key pad and the Control
Centre were checked on the TV by screenshot, and the motion with the engine's
frame counters. SystemUI is ~265 MB resident (187 MB before this layout),
because the six shelf pictures stay decoded. Live artwork runs there with the
owner's key and real lists (region IE). A cold boot is not yet checked.

Later the same day the picture keepers, the new cross-fade, the App Store icons
and the Apple-style icons switch (off and on again) were checked there, the
first with the engine's picture cache counters. Power Off and a cold boot with
this build are still not tried.

Engine traps found then: the size of a second or third CSS background is
ignored (the picture is squashed into the element), and so is `box-sizing`.
Use one background picture per element and subtract borders by hand.

Fallbacks: `install tvos` (rebuilds byte-identical, md5
`f9918d864cfdba293632631df7ce73a8`), `install free-my-tv-75u8qtuk`, or
`rollback` to stock.
