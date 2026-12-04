#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
sh tools/build-native-home.sh
mkdir -p build/native-shell
clang -fobjc-arc -Wall -Wextra -Werror -framework AppKit tools/prepare-modal-font.m -o build/native-shell/prepare-modal-font
build/native-shell/prepare-modal-font build/native-shell/modal-font.h
for component in bindings source-picker source-menu modal-paint source-catalog source-fetch shell work-worker work-loop control-loop session; do
  cc -std=c11 -O2 -Wall -Wextra -Werror -pthread -Inative/home -Inative/platform -c "native/home/$component.c" -o "build/native-shell/$component.host.o"
  ZIG_GLOBAL_CACHE_DIR=${TMPDIR:-/tmp}/arcglass-zig-cache ZIG_LOCAL_CACHE_DIR=${TMPDIR:-/tmp}/arcglass-zig-local \
  zig cc -target arm-linux-gnueabihf.2.17 -std=c11 -Os -Wall -Wextra -Werror -pthread -Inative/home -Inative/platform -c "native/home/$component.c" -o "build/native-shell/$component.arm.o"
done
clang -std=c11 -O2 -Wall -Wextra -Werror -pthread -Ibuild/native-sdk/include -Ibuild/native-home -Ibuild/native-shell -Inative/home -Inative/platform \
 native/home/renderer.c native/home/scene.c native/home/catalog.c native/home/load-assets.c native/home/input.c native/home/replay-script.c \
 native/home/preferences.c native/home/preferences-store.c native/home/wallpaper-picker.c native/home/preference-jobs.c native/home/runtime.c \
 native/home/actions.c native/home/bindings.c native/home/control-loop.c native/home/source-picker.c native/home/source-menu.c native/home/source-catalog.c \
 native/home/source-fetch.c native/home/modal-paint.c native/home/shell.c native/home/work-worker.c native/home/work-loop.c native/home/session.c \
 native/platform/control-message.c native/platform/control-client.c native/platform/control-worker.c native/platform/native-key-symbols.c native/platform/csp-key-message.c \
 tools/prove-native-shell.c -lm -o build/native-shell/prove-native-shell
echo 'Built native shell composition, CPU worker and desktop integration harness; no TV access.'
if [ "${ARCGLASS_SANITIZE:-0}" = 1 ]; then
 clang -std=c11 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Ibuild/native-sdk/include -Ibuild/native-home -Ibuild/native-shell -Inative/home -Inative/platform \
  native/home/renderer.c native/home/scene.c native/home/catalog.c native/home/load-assets.c native/home/input.c native/home/replay-script.c \
  native/home/preferences.c native/home/preferences-store.c native/home/wallpaper-picker.c native/home/preference-jobs.c native/home/runtime.c \
  native/home/actions.c native/home/bindings.c native/home/control-loop.c native/home/source-picker.c native/home/source-menu.c native/home/source-catalog.c \
  native/home/source-fetch.c native/home/modal-paint.c native/home/shell.c native/home/work-worker.c native/home/work-loop.c native/home/session.c \
  native/platform/control-message.c native/platform/control-client.c native/platform/control-worker.c native/platform/native-key-symbols.c native/platform/csp-key-message.c \
  tools/prove-native-shell.c -lm -o build/native-shell/prove-native-shell-sanitized
fi
