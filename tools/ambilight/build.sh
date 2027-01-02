#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
out=${AMBILIGHT_BUILD_DIR:-"$repo/firmware/ambilight"}
mkdir -p "$out"
# Same pinned decoder used in tools/shotconv/build.sh.
if [ ! -f "$out/stb_image.h" ]; then
    curl -fsSL https://raw.githubusercontent.com/nothings/stb/c16853e213f8452670d8ca2cc96c76e80d5144db/stb_image.h -o "$out/stb_image.h"
fi
printf '%s  %s\n' 58e0521d7072fcbbb8cb9048ac0056a5908f00bc159c93757a43d22d63f5b904 "$out/stb_image.h" | sha256sum -c --quiet
flags=(-O2 -Wall -Wextra -Wno-unused-function -I"$out" "$here/ambilight.c" "$here/serial_output.c" -lm)
cc "${flags[@]}" -o "$out/alvidaa-ambilight-host"
cc -O2 -Wall -Wextra "$here/audio-levels.c" -ldl -lm -o "$out/audio-levels-host"
if command -v arm-linux-gnueabihf-gcc >/dev/null; then
    arm-linux-gnueabihf-gcc -static -march=armv7-a -mfpu=neon -mfloat-abi=hard "${flags[@]}" -o "$out/alvidaa-ambilight"
elif [ -x "$repo/firmware/toolchain/cc-wrapper.sh" ]; then
    "$repo/firmware/toolchain/cc-wrapper.sh" -static -mcpu=cortex_a7 "${flags[@]}" -o "$out/alvidaa-ambilight"
elif [ -x "$repo/firmware/arm-runtime/toolchain/bin/arm-buildroot-linux-gnueabihf-gcc" ]; then
    "$repo/firmware/arm-runtime/toolchain/bin/arm-buildroot-linux-gnueabihf-gcc" -static -march=armv7-a -mfpu=neon -mfloat-abi=hard "${flags[@]}" -o "$out/alvidaa-ambilight"
else
    # Portable fallback: zig cc (https://ziglang.org) cross-compiles without a
    # vendor SDK. Renderer = static musl (standalone); capture probe = dynamic
    # glibc 2.31 (it must dlopen the vendor's glibc DSOs at runtime).
    if zig version >/dev/null 2>&1; then
        zig=zig
    elif [ -x "$HOME/.cache/zig/zig" ]; then
        zig="$HOME/.cache/zig/zig"
    else
        zig=
        echo 'zig not found; fetching it (one-off, ~45 MB)' >&2
        mkdir -p "$HOME/.cache/zig"
        # SHA256 from the official release (ziglang.org/download/index.json).
        zurl= zsha=
        case "$(uname -m)" in
            x86_64) zurl=https://ziglang.org/download/0.14.0/zig-linux-x86_64-0.14.0.tar.xz; zsha=473ec26806133cf4d1918caf1a410f8403a13d979726a9045b421b685031a982 ;;
            aarch64) zurl=https://ziglang.org/download/0.14.0/zig-linux-aarch64-0.14.0.tar.xz; zsha=ab64e3ea277f6fc5f3d723dcd95d9ce1ab282c8ed0f431b4de880d30df891e4f ;;
        esac
        if [ -n "$zurl" ] && curl -fsSL "$zurl" -o "$HOME/.cache/zig/zig.txz" 2>/dev/null \
            && printf '%s  %s\n' "$zsha" "$HOME/.cache/zig/zig.txz" | sha256sum -c --quiet; then
            tar -xf "$HOME/.cache/zig/zig.txz" -C "$HOME/.cache/zig" --strip-components=1
            zig="$HOME/.cache/zig/zig"
        else
            echo 'zig download failed or checksum mismatch' >&2
        fi
    fi
    if [ -n "$zig" ]; then
        "$zig" cc -O2 -Wall -Wextra -static -target arm-linux-musleabi -mcpu=cortex_a7 \
            -I"$out" "$here/ambilight.c" "$here/serial_output.c" -lm \
            -o "$out/alvidaa-ambilight"
        # The capture probe links dynamically against the TV's own glibc
        # (>= 2.17); dlopen resolves libHui.so at runtime.
        "$zig" cc -O2 -Wall -Wextra -target arm-linux-gnueabihf.2.31 -mcpu=cortex_a7 \
            "$here/hui-capture.c" -ldl -o "$out/hui-capture"
        echo 'zig fallback: built alvidaa-ambilight (static musl) and hui-capture (dynamic glibc)' >&2
    else
        echo 'ARMv7 cross-compiler missing; alvidaa-ambilight was not built' >&2
    fi
fi
file "$out/alvidaa-ambilight-host"
if [ -f "$out/alvidaa-ambilight" ]; then
    file "$out/alvidaa-ambilight"
fi
# The vendor DSO probe needs glibc (the sender above is standalone/static).
glibc_cc=${AMBILIGHT_GLIBC_CC:-"$repo/firmware/arm-runtime-sup/toolchain/bin/arm-buildroot-linux-gnueabihf-gcc"}
if [ ! -x "$glibc_cc" ] && [ -x "$repo/firmware/arm-runtime/toolchain/bin/arm-buildroot-linux-gnueabihf-gcc" ]; then
    glibc_cc="$repo/firmware/arm-runtime/toolchain/bin/arm-buildroot-linux-gnueabihf-gcc"
fi
if [ -x "$glibc_cc" ]; then
    "$glibc_cc" -O2 -Wall -Wextra "$here/hui-capabilities.c" -ldl -o "$out/hui-capabilities"
    "$glibc_cc" -O2 -Wall -Wextra "$here/audio-levels.c" -ldl -lm -o "$out/audio-levels"
    "$glibc_cc" -O2 -Wall -Wextra "$here/hui-capture.c" -ldl -o "$out/hui-capture"
    file "$out/hui-capabilities" "$out/audio-levels" "$out/hui-capture"
else
    echo 'glibc ARM SDK missing; hui-capabilities and audio-levels were not built' >&2
fi
