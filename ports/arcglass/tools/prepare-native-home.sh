#!/bin/sh
set -eu
mkdir -p build/native-home
CLANG_MODULE_CACHE_PATH=${TMPDIR:-/tmp}/arcglass-clang-cache \
  clang -O2 -fobjc-arc -Wall -Wextra -Werror -framework AppKit \
  tools/prepare-native-home.m -o build/native-home/prepare-assets
build/native-home/prepare-assets --self-test
build/native-home/prepare-assets "$PWD" "$PWD/build/native-home"
cp native/home/preview.keys build/native-home/preview.keys
