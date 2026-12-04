#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
mkdir -p "$ROOT/build/go-cache"
cd "$ROOT/control"
GOTOOLCHAIN=local GOPROXY=off GOWORK=off GOCACHE="$ROOT/build/go-cache" \
 CGO_ENABLED=0 GOOS=linux GOARCH=arm GOARM=7 \
 go build -trimpath -ldflags '-s -w' -o "$ROOT/build/arcglass-control-armv7" .
file "$ROOT/build/arcglass-control-armv7"
