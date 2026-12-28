/* MIT. Minimal Flat theme (inspired by launcher/next/minimal.html by @SayanthD). */
#ifndef ALVIDAA_THEMES_MINIMAL_HPP
#define ALVIDAA_THEMES_MINIMAL_HPP
#include "theme.hpp"

namespace alvidaa {
namespace themes {
namespace minimal {

inline void drawBackground(Canvas& c, const View&) {
  c.rect(0, 0, 1920, 1080, 0xff0c0d10);
}

inline void drawHome(Canvas& c, const View& v) {
  const auto& inputs = *v.inputs;
  const auto& shortcuts = *v.shortcuts;
  int liveCount = 0;
  for (const InputView& in : inputs)
    if (in.connected && !v.snapshot) ++liveCount;

  // Flat-dark top bar — clock on the left, clear of the right-side widgets
  c.text(v.timeText, 80, 40, 520, 52, 0xfff3f4f6, 400);
  c.text(v.dateText, 82, 100, 440, 16, 0xff7b8290, 500);
  c.rect(1104, 62, 10, 10, liveCount > 0 ? 0xff34d399 : 0xff525866, 5);
  c.text("ALVIDAA", 1126, 54, 300, 20, 0xff8b92a0, 600);
  c.rect(80, 148, 1760, 1, 0xff1e222b);

  // Section 1: Inputs (flat matte tiles)
  c.text("INPUTS", 80, 186, 400, 16, v.onDock ? 0xfff3f4f6 : 0xff7b8290, 600);
  int start = (v.dock / 6) * 6;
  int end = std::min(static_cast<int>(inputs.size()), start + 6);
  int fx = -1, fy = 0, fw = 0;
  for (int i = start; i < end; i++) {
    const InputView& in = inputs[static_cast<size_t>(i)];
    int x = 80 + (i - start) * 296, ty = 222;
    bool focused = v.onDock && i == v.dock;
    c.rect(x, ty, 276, 136, focused ? 0xff1c202a : 0xff13161d, 12);
    if (focused) {
      c.rect(x, ty, 276, 2, 0xfff3f4f6);
      fx = x;
      fy = ty + 134;
      fw = 276;
    }
    c.rect(x + 20, ty + 24, 10, 10, in.connected && !v.snapshot ? 0xff34d399 : 0xff525866, 5);
    c.text(in.connected && !v.snapshot ? "LIVE" : in.isBoot ? "BOOT" : "STANDBY",
           x + 38, ty + 18, 140, 15, in.connected && !v.snapshot ? 0xff34d399 : 0xff7b8290, 600);
    if (i < 9) c.text(std::to_string(i + 1), x + 232, ty + 18, 28, 16, 0xff7b8290, 600, 2);
    c.text(clipUtf8(in.label, 18), x + 20, ty + 64, 236, 26,
           focused ? 0xffffffff : 0xffcbd5e1, 600);
    const std::string port = in.portName.empty() ? in.id : in.portName;
    c.text(clipUtf8(port, 20), x + 20, ty + 100, 236, 15, 0xff7b8290, 500);
    if (v.onDock) v.hit(x, ty, 276, 136, i);
  }

  // Section 2: Apps & Shortcuts (flat matte tiles)
  c.text("APPS & SHORTCUTS", 80, 432, 500, 16, v.onShortcuts ? 0xfff3f4f6 : 0xff7b8290, 600);
  int scCount = static_cast<int>(shortcuts.size());
  int scStart = (v.shortcut / 6) * 6;
  int scEnd = std::min(scCount, scStart + 6);
  for (int i = scStart; i < scEnd; i++) {
    const ShortcutView& sc = shortcuts[static_cast<size_t>(i)];
    int x = 80 + (i - scStart) * 296, ty = 468;
    bool focused = v.onShortcuts && i == v.shortcut;
    c.rect(x, ty, 276, 148, focused ? 0xff1c202a : 0xff13161d, 12);
    if (focused) {
      c.rect(x, ty, 276, 2, 0xfff3f4f6);
      fx = x;
      fy = ty + 146;
      fw = 276;
    }
    if (sc.isPlaceholder) {
      c.rect(x + 20, ty + 24, 44, 44, 0x18ffffff, 10);
      if (v.onShortcuts) v.hit(x, ty, 276, 148, i);
      continue;
    }
    if (!sc.isDoor && !sc.iconKey.empty())
      c.image(sc.iconKey, x + 20, ty + 22, 48, 48, 0);
    else if (!sc.isDoor) {
      c.rect(x + 20, ty + 22, 48, 48, sc.brandColor, 10);
      c.text(sc.initial, x + 20, ty + 30, 48, 28, 0xffffffff, 600, 1);
    } else {
      c.rect(x + 20, ty + 28, 12, 12, sc.isHomeSettings ? 0xff38bdf8 : 0xfff3f4f6, 6);
    }
    c.text(clipUtf8(sc.label, 18), x + 20, ty + 94, 236, 24,
           focused ? 0xffffffff : 0xffcbd5e1, 600);
    if (v.onShortcuts) v.hit(x, ty, 276, 148, i);
  }
  if (fx >= 0) v.drawFocusBar(c, fx, fy, fw, 2, 0xfff3f4f6, 0);

  // Bottom minimal cue
  c.rect(80, 960, 1760, 1, 0xff1e222b);
  std::string cue = v.onShortcuts
      ? v.shortcutSub
      : (!inputs.empty()
             ? clipUtf8(inputs[static_cast<size_t>(v.dock)].label, 28) +
                   "  ·  OK to switch  ·  ↓ Apps & Settings"
             : "OK to select");
  c.text(cue, 80, 986, 1760, 18, 0xff7b8290, 500);
}

inline ThemeSpec spec() {
  return {"minimal", "Minimal Flat", 0xfff3f4f6, drawBackground, drawHome};
}

}  // namespace minimal
}  // namespace themes
}  // namespace alvidaa
#endif
