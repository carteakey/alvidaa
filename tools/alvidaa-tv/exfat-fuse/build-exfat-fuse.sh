#!/bin/sh
# Build the FUSE exFAT driver for the 55M650ME (VIDAA U09.62, armv7l).
#
# The TV's own kernel has no exFAT filesystem and refuses to register one
# at runtime (register_filesystem() returns -EBUSY), so the exFAT driver
# has to live in user space.  The kernel already carries FUSE
# (/proc/filesystems: fuse, fuseblk) and /dev/fuse, so we cross-build a
# static armv7 'mount.exfat-fuse' and run it on the TV.
#
# Ingredients (both upstream, both fetched here):
#   libfuse 2.9.9  - https://github.com/libfuse/libfuse
#   relan/exfat    - https://github.com/relan/exfat  (FUSE exfat 1.4.0)
#
# The cross toolchain is musl.cc's arm-linux-musleabihf (gcc 11.2).  The
# result is linked -static, so the TV needs no extra shared library.
#
# Usage:  sh build-exfat-fuse.sh [build-dir]
# Result: <build-dir>/exfat-master/fuse/mount.exfat-fuse.static

set -eu

BUILD=${1:-$HOME/alvidaa-recovery/build}
TC=$BUILD/arm-linux-musleabihf-cross
PREFIX=$BUILD/armfuse
EXFAT_PREFIX=$BUILD/armexfat

echo "== build dir: $BUILD"
mkdir -p "$BUILD"

# ---- 1. the cross toolchain -------------------------------------------
if [ ! -x "$TC/bin/arm-linux-musleabihf-gcc" ]; then
	cd "$BUILD"
	[ -f arm-linux-musleabihf-cross.tgz ] || curl -sL -o arm-linux-musleabihf-cross.tgz https://musl.cc/arm-linux-musleabihf-cross.tgz
	tar xzf arm-linux-musleabihf-cross.tgz
fi
PATH="$TC/bin:$PATH"
export PATH
arm-linux-musleabihf-gcc --version | head -1

# ---- 2. libfuse 2.9.9 (static) ----------------------------------------
cd "$BUILD"
[ -d libfuse-fuse-2.9.9 ] || {
	[ -f libfuse-2.9.9.tar.gz ] || curl -sL -o libfuse-2.9.9.tar.gz https://codeload.github.com/libfuse/libfuse/tar.gz/refs/tags/fuse-2.9.9
	tar xzf libfuse-2.9.9.tar.gz
}
cd libfuse-fuse-2.9.9
[ -x configure ] || autoreconf -i -f
if [ ! -f "$PREFIX/lib/libfuse.a" ]; then
	./configure --host=arm-linux-musleabihf --prefix="$PREFIX" \
		--enable-static --disable-shared > "$BUILD/libfuse-configure.log" 2>&1
	make -j"$(nproc)" > "$BUILD/libfuse-make.log" 2>&1
	make install >> "$BUILD/libfuse-make.log" 2>&1 || true
fi
[ -f "$PREFIX/lib/libfuse.a" ] || { echo "libfuse.a missing"; exit 1; }

# a .pc for the cross build (the release tarball has none for the target)
mkdir -p "$PREFIX/lib/pkgconfig"
cat > "$PREFIX/lib/pkgconfig/fuse.pc" <<EOF
prefix=$PREFIX
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: fuse
Description: Filesystem in Userspace
Version: 2.9.9
Libs: -L\${libdir} -lfuse
Cflags: -I\${includedir}/fuse -D_FILE_OFFSET_BITS=64
EOF

# ---- 3. relan/exfat (the FUSE driver) ---------------------------------
cd "$BUILD"
[ -d exfat-master ] || {
	[ -f relan-exfat.tar.gz ] || curl -sL -o relan-exfat.tar.gz https://codeload.github.com/relan/exfat/tar.gz/refs/heads/master
	tar xzf relan-exfat.tar.gz
}
cd exfat-master
[ -x configure ] || autoreconf -i -f
PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig" ./configure --host=arm-linux-musleabihf \
	--prefix="$EXFAT_PREFIX" --disable-shared --enable-static \
	> "$BUILD/exfat-configure.log" 2>&1
make -j"$(nproc)" > "$BUILD/exfat-make.log" 2>&1

# ---- 4. relink the driver fully static --------------------------------
cd fuse
arm-linux-musleabihf-gcc -static -I"$PREFIX/include/fuse" -D_FILE_OFFSET_BITS=64 -g -O2 \
	-o mount.exfat-fuse.static mount_exfat_fuse-main.o ../libexfat/libexfat.a \
	"$PREFIX/lib/libfuse.a" -lpthread
ls -l mount.exfat-fuse.static
file mount.exfat-fuse.static

echo "== done: $BUILD/exfat-master/fuse/mount.exfat-fuse.static"
echo "== push it with: vidaa-su push mount.exfat-fuse.static /var/local/alvidaa/mount.exfat-fuse 0755"
