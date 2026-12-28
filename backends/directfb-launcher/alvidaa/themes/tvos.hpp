/* MIT. tvOS Home theme (inspired by tools/launcher-host/native-tvos.js by @SGNight). */
#ifndef ALVIDAA_THEMES_TVOS_HPP
#define ALVIDAA_THEMES_TVOS_HPP
#include "theme.hpp"

namespace alvidaa {
namespace themes {
namespace tvos {

inline void drawBackground(Canvas& c, const View& v) {
  drawWallpaperBackdrop(c, v);
  drawFavoriteGlow(c, v);
}

inline void drawHome(Canvas& c, const View& v) {
  const auto& inputs = *v.inputs;
  const auto& shortcuts = *v.shortcuts;
  int liveCount = 0;
  for (const InputView& in : inputs)
    if (in.connected && !v.snapshot) ++liveCount;

  // Top-left date & clock (kept clear of the right-side weather widget)
  c.text(v.timeText, 96, 44, 440, 62, 0xfff8fafc, 300);
  c.text(v.dateText, 98, 120, 440, 18, 0xff94a3b8, 600);

  // Status pill, under the clock
  c.rect(96, 152, 310, 44, 0x8c121722, 22);
  c.rect(116, 169, 10, 10, liveCount > 0 ? 0xff34d399 : 0xff64748b, 5);
  std::string pill = liveCount > 0
      ? (std::to_string(liveCount) + " LIVE  ·  " + std::to_string(v.appsCount) + " APPS")
      : (std::to_string(v.appsCount) + " APPS  ·  " + std::to_string(inputs.size()) + " INPUTS");
  c.text(pill, 136, 161, 254, 18, 0xffcbd5e1, 600);

  // Hero for whichever band has focus
  int scCount = static_cast<int>(shortcuts.size());
  std::string heroTitle, heroSub;
  uint32_t heroDot = 0xff94a3b8;
  if (v.onShortcuts && v.shortcut >= 0 && v.shortcut < scCount) {
    const ShortcutView& sc = shortcuts[static_cast<size_t>(v.shortcut)];
    heroTitle = sc.isApps ? "All Apps" : clipUtf8(sc.label, 28);
    heroDot = sc.isApps         ? 0xfff8fafc
              : sc.isPlaceholder ? 0xff64748b
              : sc.isFavorite    ? sc.brandColor
              : sc.isHomeSettings ? 0xff38bdf8
                                  : 0xff94a3b8;
    heroSub = v.shortcutSub;
  } else if (!inputs.empty()) {
    const InputView& focus = inputs[static_cast<size_t>(v.dock)];
    heroTitle = clipUtf8(focus.label, 28);
    heroDot = focus.connected && !v.snapshot ? 0xff10b981 : 0xff64748b;
    heroSub = v.snapshot      ? "Saved status"
              : focus.connected ? "Live signal"
              : focus.signalKnown ? "Standby"
                                  : "Signal unknown";
    if (!focus.portTag.empty()) heroSub += "  ·  " + focus.portTag;
    heroSub += "  ·  OK to switch";
  } else {
    heroTitle = "Home";
    heroSub = "No inputs reported";
  }
  c.text(heroTitle, 96, 260, 1500, 76, 0xfff8fafc, 700);
  c.rect(98, 368, 12, 12, heroDot, 6);
  c.text(heroSub, 122, 358, 1500, 24, 0xffcbd5e1, 500);

  // Primary lower band: wide frosted glass plates
  c.text("APPS & DESTINATIONS", 96, 530, 600, 18, v.onShortcuts ? 0xffe2e8f0 : 0xff64748b, 600);
  int scStart = (v.shortcut / 6) * 6;
  int scEnd = std::min(scCount, scStart + 6);
  int fx = -1, fy = 0, fw = 0;
  for (int i = scStart; i < scEnd; i++) {
    const ShortcutView& sc = shortcuts[static_cast<size_t>(i)];
    int x = 96 + (i - scStart) * 288, ty = 566;
    bool focused = v.onShortcuts && i == v.shortcut;
    c.gradient(x, ty, 268, 168, focused ? 0xe82a3446 : 0xb8121824,
               focused ? 0xe818202e : 0xb80b0f18, 24);
    if (focused) {
      c.rect(x + 24, ty, 220, 3, 0xd0ffffff);
      fx = x + 24;
      fy = ty + 165;
      fw = 220;
    }
    if (sc.isPlaceholder) {
      c.rect(x + 102, ty + 30, 64, 64, 0x18ffffff, 16);
      if (v.onShortcuts) v.hit(x, ty, 268, 168, i);
      continue;
    }
    if (sc.isDoor)
      c.image(sc.iconKey, x + 72, ty + 24, 124, 84, 0);
    else if (!sc.iconKey.empty())
      c.image(sc.iconKey, x + 102, ty + 28, 64, 64, 0);
    else {
      c.rect(x + 102, ty + 28, 64, 64, sc.brandColor, 16);
      c.text(sc.initial, x + 102, ty + 39, 64, 38, 0xffffffff, 600, 1);
    }
    c.text(clipUtf8(sc.label, 19), x + 12, ty + 118, 244, 22,
           focused ? 0xffffffff : 0xffcbd5e1, 500, 1);
    if (v.onShortcuts) v.hit(x, ty, 268, 168, i);
  }
  if (scStart) c.text("‹", 64, 630, 24, 32, 0xff94a3b8, 500, 1);
  if (scEnd < scCount) c.text("›", 1832, 630, 24, 32, 0xff94a3b8, 500, 1);

  // Quiet bottom input chip line
  c.text("INPUTS", 96, 796, 400, 18, v.onDock ? 0xffe2e8f0 : 0xff64748b, 600);
  int start = (v.dock / 6) * 6;
  int end = std::min(static_cast<int>(inputs.size()), start + 6);
  for (int i = start; i < end; i++) {
    const InputView& in = inputs[static_cast<size_t>(i)];
    int x = 96 + (i - start) * 288, ty = 830;
    bool focused = v.onDock && i == v.dock;
    c.gradient(x, ty, 268, 108, focused ? 0xf0243044 : 0xaa111622,
               focused ? 0xf0151d2b : 0xaa0b0e16, 20);
    if (focused) {
      c.rect(x + 20, ty, 228, 2, 0xc0ffffff);
      fx = x + 20;
      fy = ty + 105;
      fw = 228;
    }
    c.rect(x + 18, ty + 20, 10, 10, in.connected && !v.snapshot ? 0xff10b981 : 0xff475569, 5);
    if (i < 9) {
      c.rect(x + 224, ty + 14, 28, 28, focused ? 0x30ffffff : 0x10ffffff, 8);
      c.text(std::to_string(i + 1), x + 224, ty + 17, 28, 16, 0xff94a3b8, 600, 1);
    }
    if (in.iconKey.empty())
      c.image(in.artKey, x + 18, ty + 44, 68, 46, 0);
    else
      c.image(in.iconKey, x + 24, ty + 44, 44, 44, 0);
    c.text(clipUtf8(in.label, 14), x + 94, ty + 48, 160, 22, focused ? 0xffffffff : 0xff94a3b8, 600);
    c.text(in.connected && !v.snapshot ? "LIVE" : in.isBoot ? "BOOT" : "STANDBY",
           x + 94, ty + 76, 140, 14, in.connected && !v.snapshot ? 0xff34d399 : 0xff64748b, 600);
    if (v.onDock) v.hit(x, ty, 268, 108, i);
  }
  if (start) c.text("‹", 64, 866, 24, 32, 0xff94a3b8, 500, 1);
  if (end < static_cast<int>(inputs.size())) c.text("›", 1832, 866, 24, 32, 0xff94a3b8, 500, 1);
  if (fx >= 0) v.drawFocusBar(c, fx, fy, fw, 3, 0xfff8fafc, 1);
  c.text("↑ Inputs   ·   ↓ Apps & Settings   ·   OK to open", 96, 970, 1000, 17, 0xff64748b, 500);
}

inline ThemeSpec spec() {
  return {"tvos", "tvOS Home", 0xfff3f4f6, drawBackground, drawHome};
}

}  // namespace tvos
}  // namespace themes
}  // namespace alvidaa
#endif
