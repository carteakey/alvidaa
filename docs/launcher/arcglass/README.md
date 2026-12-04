# ArcGlass

ArcGlass is an optional Home screen for Hisense VIDAA TVs. A six-app glass dock follows the TV's Home row. All Apps shows the remaining installed apps once. Hold OK to move an app within either section. The Sources tile stays in the second grid slot when another tile is available. Arrows browse the frosted chooser, BACK restores focus and selecting TV Channels asks for confirmation.

| How you run it | What you get |
| --- | --- |
| **On the 50A6Q with the TV-local session** | The registered frosted launcher, one paired controller, physical HOME and INPUT, two-way VIDAA order, short-standby return and stock recovery. The tested setup needs owner administrative access and an explicit start for each full boot. [Device source, build and teardown](../../../ports/arcglass/README.md) |
| **In the TV browser with a standard paired ALVIDAA bridge** | The same dock, app discovery and Sources UI. Tile moves are saved in that browser. A changed TV sequence takes precedence. VIDAA owns global keys in this mode. [Upstream quick start](../../../README.md#quickstart--the-launcher) |
| **As a graphics experiment** | The native C/OpenGL ES renderer and desktop/WASM hosts, input and lifecycle components, measurements and the observed limits of retaining Home through other apps. [Results and research](RESEARCH.md) |

To try the browser mode, run the paired Python server or Go bridge from this branch, then open `/arcglass/` at that bridge's address. The Python quick start uses `http://<server-ip>:8765/arcglass/`. Press RIGHT to move along the dock, DOWN for All Apps and OK to open. To leave, visit `/` or use the TV's normal Home controls. To try the physical controls and move tiles back into VIDAA, follow the TV-local setup above.

## Screenshots from the physical TV

These captures show the Q0721 development build with the owner's wallpaper and app artwork. The public build uses ALVIDAA backgrounds and installed-app icons. Owners can build with their own gallery and banner art.

![ArcGlass Home with YouTube selected in the six-app dock](home.jpg)

![All Apps below the dock, with Sources in the second grid slot](all-apps.jpg)

![The frosted Sources chooser over ArcGlass Home](sources.jpg)

Hardware observations cover one retail Hisense 50A6Q on firmware V0000.09.61B.Q0721. [Hardware and research record](RESEARCH.md) · [Measurements](measurements.json)
