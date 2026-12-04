#!/bin/sh
# This static input-only helper uses Linux ioctls, not vendor graphics/libc APIs.
set -eu
mkdir -p build
ZIG_GLOBAL_CACHE_DIR=${TMPDIR:-/tmp}/arcglass-zig-cache \
ZIG_LOCAL_CACHE_DIR=${TMPDIR:-/tmp}/arcglass-zig-local \
zig cc -target arm-linux-musleabihf -static -Os -Wall -Wextra -Werror \
  native/key-router.c -o build/arcglass-key-router
