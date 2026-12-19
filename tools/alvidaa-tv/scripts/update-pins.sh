#!/bin/sh
# Rewrite the pins in deploy.sh from the artifacts the host serves.
#
#   scripts/update-pins.sh [artifact-dir]
#
# The artifact dir is the directory the host serves (the default is
# ~/alvidaa-recovery): the files there are what the TV downloads, so the
# pins have to be their hashes.  Run it after a build, and after any
# change to the hardening loop or a service script - a stale pin makes
# the deploy refuse the file it was written for.
#
# The pins are named after what they pin, so the file they are in says
# what it is for.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ART=${1:-$HOME/alvidaa-recovery}
DEPLOY=$HERE/../deploy.sh

pin() {
  NAME=$1
  FILE=$2
  SUM=$(sha256sum "$ART/$FILE" | cut -d" " -f1)
  if grep -q "^$NAME=" "$DEPLOY"; then
    sed -i "s/^$NAME=.*/$NAME=$SUM/" "$DEPLOY"
  else
    echo "update-pins: $NAME is not in $DEPLOY" >&2
    exit 1
  fi
  echo "$NAME=$SUM"
}

pin SU_SHA vidaa-su.armv7
pin ADB_SHA vidaa-adblocker.armv7
pin UPD_SHA vidaa-adblocker-update.armv7
pin CA_SHA ca-bundle.crt
pin ADBLOCKER_SERVICE_SHA vidaa-adblocker-service.sh
pin HARDENING_SHA alvidaa-hardening.sh
pin LAUNCH_SHA vidaa-su-service.sh
pin DEFAULT_SHA default-blocklist.txt
pin FIXNET_SHA fix-app-network.sh
pin FREEZE_SHA alvidaa-freeze.sh
echo "update-pins: the pins in $DEPLOY are current"
