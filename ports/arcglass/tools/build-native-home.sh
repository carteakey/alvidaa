#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
test -f build/native-sdk/include/GLES2/gl2.h || { echo 'Prepare the local native SDK first.' >&2; exit 1; }
mkdir -p build/native-home
cp native/home/native-replay.keys build/native-home/native-replay.keys
cp native/home/dock-replay.keys build/native-home/dock-replay.keys
cp native/home/dock-reload.keys build/native-home/dock-reload.keys
cp native/home/wallpaper-replay.keys build/native-home/wallpaper-replay.keys
cp native/home/wallpaper-reload.keys build/native-home/wallpaper-reload.keys
python3 - <<'PY'
import json
from pathlib import Path
root = Path('native/home')
out = Path('build/native-home/native-home-shaders.h')
out.write_text('/* Generated from the canonical GLSL files; do not edit. */\n' +
    '\n'.join('static const char *ag_home_quad_' + label + '_source = ' +
        json.dumps((root / filename).read_text()) + ';'
        for label, filename in [('vertex', 'quad.vert'), ('fragment', 'quad.frag')]) + '\n')
PY
clang -std=c11 -O2 -Wall -Wextra -Werror -Ibuild/native-sdk/include \
  -Ibuild/native-home -Inative/home -Inative/platform \
  native/home/renderer.c native/home/scene.c native/home/catalog.c \
  native/home/input.c native/home/replay-script.c native/home/preferences.c \
  native/home/preferences-store.c native/home/load-assets.c native/home/wallpaper-picker.c \
  native/home/preference-jobs.c native/home/runtime.c native/home/actions.c \
  native/platform/control-message.c \
  native/platform/native-key-symbols.c \
  native/platform/csp-key-message.c tools/preview-native-home.c \
  -o build/native-home/preview-native-home
clang -std=c11 -O2 -Wall -Wextra -Werror -Ibuild/native-sdk/include \
  -Ibuild/native-home -Inative/home -Inative/platform \
  native/home/renderer.c native/home/scene.c native/home/catalog.c \
  native/home/input.c native/home/replay-script.c native/home/preferences.c \
  native/home/preferences-store.c native/home/load-assets.c native/home/wallpaper-picker.c \
  native/home/preference-jobs.c native/home/runtime.c native/home/actions.c \
  native/platform/control-message.c \
  native/platform/native-key-symbols.c native/platform/csp-key-message.c \
  tools/prove-native-runtime.c -o build/native-home/prove-native-runtime
ZIG_GLOBAL_CACHE_DIR=${TMPDIR:-/tmp}/arcglass-zig-cache \
ZIG_LOCAL_CACHE_DIR=${TMPDIR:-/tmp}/arcglass-zig-local \
zig cc -target arm-linux-gnueabihf.2.17 -std=c11 -Os -Wall -Wextra -Werror \
  -Ibuild/native-sdk/include -Ibuild/native-home -Inative/home \
  -c native/home/renderer.c -o build/native-home/renderer.arm.o
for component in scene catalog input replay-script preferences preferences-store load-assets wallpaper-picker preference-jobs runtime actions; do
  ZIG_GLOBAL_CACHE_DIR=${TMPDIR:-/tmp}/arcglass-zig-cache \
  ZIG_LOCAL_CACHE_DIR=${TMPDIR:-/tmp}/arcglass-zig-local \
  zig cc -target arm-linux-gnueabihf.2.17 -std=c11 -Os -Wall -Wextra -Werror \
    -Inative/home -Inative/platform -c "native/home/$component.c" -o "build/native-home/$component.arm.o"
done
echo 'Built host preview/runtime proof and ARM Home renderer/runtime/preference objects; no TV access.'
