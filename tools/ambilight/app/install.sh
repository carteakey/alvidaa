#!/usr/bin/env bash
# Ambilight app on the 43A5FE. See README.md in this directory.
# Usage: TV_HOST=<ip> install.sh build|install|status|uninstall
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
out=${AMBILIGHT_BUILD_DIR:-$repo/firmware/ambilight}
tv=${AMBILIGHT_TV:-$repo/server/tv}
D=/APPS/tiles/ambilight
ICON=/APPS/alvidaa/directfb/assets/app_tile_ambilight.rgba
APPS=/APPS/websdk/Appinfo.json
HOOK=/var/local/otaTest.sh
B=/var/local/tvtools/busybox

put() { # local file, TV path, mode: staged next to the target, checked, then renamed
    local sum; sum=$(md5sum < "$1")
    "$tv" "umask 077; cat > $2.new && [ \"\$(md5sum < $2.new)\" = \"$sum\" ] && chmod $3 $2.new && mv $2.new $2" < "$1" ||
        { echo "transfer failed: $2" >&2; exit 1; }
}

edit_tiles() { # add|remove: changes only our row and keeps the file's owner and mode
    local work before; work=$(mktemp -d)
    if ! "$tv" "[ -f $APPS ]"; then
        echo "no tile list at $APPS on this TV: skipping the Ambilight tile" >&2
        rm -rf "$work"; return 0
    fi
    "$tv" "cat $APPS" > "$work/old"
    before=$(md5sum < "$work/old")
    python3 - "$1" "$work/old" "$work/new" <<'PY'
import json, sys
action, old, new = sys.argv[1:]
data = json.load(open(old, encoding='utf-8'))
rows = data['AppInfo']
assert isinstance(rows, list)
kept = [r for r in rows if not (isinstance(r, dict) and r.get('Id') == 'ambilight')]
if action == 'add':
    url = 'http://127.0.0.1:8871/'
    kept.append({'Id': 'ambilight', 'AppName': 'Ambilight', 'Title': 'Ambilight', 'URL': url, 'StartCommand': url,
                 'Type': 'Browser', 'StoreType': '99', 'RunTimes': 0, 'PreInstall': False})
data['AppInfo'] = kept
json.dump(data, open(new, 'w', encoding='utf-8'), indent=2, ensure_ascii=False)
PY
    local after; after=$(md5sum < "$work/new")
    "$tv" "set -e; cat > /tmp/alvidaa-appinfo.new
        [ \"\$(md5sum < /tmp/alvidaa-appinfo.new)\" = \"$after\" ] || { echo 'transfer mismatch' >&2; exit 1; }
        [ \"\$(md5sum < $APPS)\" = \"$before\" ] || { echo 'tile list changed meanwhile, run again' >&2; exit 1; }
        [ -e $APPS.bak-pre-ambilight ] || cp -p $APPS $APPS.bak-pre-ambilight
        cat /tmp/alvidaa-appinfo.new > $APPS; rm -f /tmp/alvidaa-appinfo.new; sync
        [ \"\$(md5sum < $APPS)\" = \"$after\" ]" < "$work/new"
    rm -rf "$work"
}

stop_service="if [ -d $D/service/supervise ] && $B sv status $D/service >/dev/null 2>&1; then
    $B sv exit $D/service >/dev/null; n=0
    while $B sv status $D/service >/dev/null 2>&1; do n=\$((n+1)); [ \$n -le 10 ] || { echo 'the running service did not stop' >&2; exit 1; }; sleep 1; done
fi"

case "${1:-}" in
build)
    go=${GO:-$repo/firmware/moonlight/runtime43/go/bin/go}
    (cd "$here" && "$go" test . && CGO_ENABLED=0 GOOS=linux GOARCH=arm GOARM=7 "$go" build -trimpath -ldflags='-s -w' -o "$out/ambilight-app-arm" .)
    ;;
install)
    for f in "$out/ambilight-app-arm" "$out/hui-capabilities" "$out/audio-levels" "$out/app_tile_ambilight.rgba"; do
        [ -s "$f" ] || { echo "missing $f (see README.md)" >&2; exit 1; }
    done
    NT="$repo/tools/launcher-host/never-touch.cjs" node -e \
        'for(const p of process.argv.slice(1))require(process.env.NT).assertSafe(p)' "$D/ambilight-app" "$ICON" "$APPS" "$HOOK"
    # Portable: any rooted VIDAA TV with the tvtools BusyBox and the boot hook.
    # The capture program is hui-capture.c (portable probe) when built, else the
    # older hui-capabilities.c; both keep the same argv surface.
    "$tv" "[ -x $B ] && [ -f $HOOK ] || { echo 'refusing: BusyBox or boot hook missing' >&2; exit 1; }
        umask 022; mkdir -p $D/service; $stop_service"
    put "$out/ambilight-app-arm" $D/ambilight-app 755
    if [ -f "$out/hui-capture" ]; then put "$out/hui-capture" $D/hui-capture 755
    else put "$out/hui-capabilities" $D/hui-capabilities 755; fi
    put "$out/audio-levels" $D/audio-levels 755
    put "$here/service/run" $D/service/run 755
    put "$here/service/finish" $D/service/finish 755
    if [ -d /APPS/alvidaa/directfb/assets ]; then
        put "$out/app_tile_ambilight.rgba" $ICON 644
    else
        echo "no DirectFB assets dir on this TV: skipping the tile icon" >&2
    fi
    "$tv" "set -e; H=$HOOK; N=\$H.new-ambilight
        if ! grep -q 'BEGIN ALVIDAA_AMBILIGHT_V1' \$H; then
            [ -e \$H.pre-ambilight ] || cp -p \$H \$H.pre-ambilight
            cp -p \$H \$N; cat >> \$N; sh -n \$N; mv \$N \$H
        fi; sync" <<FRAG
# BEGIN ALVIDAA_AMBILIGHT_V1
if [ -x $D/service/run ] && [ ! -e $D/disabled ]; then
    $B setsid $B runsv $D/service </dev/null >/dev/null 2>&1 &
fi
# END ALVIDAA_AMBILIGHT_V1
FRAG
    "$tv" "rm -f $D/disabled; $B setsid $B runsv $D/service </dev/null >/dev/null 2>&1 &"
    edit_tiles add
    sleep 2
    "$0" status
    ;;
status)
    "$tv" "$B sv status $D/service; $B tail -n 5 /tmp/alvidaa-ambilight.log; grep -c 'BEGIN ALVIDAA_AMBILIGHT_V1' $HOOK; grep -c '\"ambilight\"' $APPS; ls -l /dev/ttyUSB* 2>/dev/null || echo 'no USB serial board'"
    ;;
uninstall)
    "$tv" "set -e; $stop_service
        H=$HOOK; N=\$H.new-ambilight
        if grep -q 'BEGIN ALVIDAA_AMBILIGHT_V1' \$H; then
            cp -p \$H \$N; sed '/^# BEGIN ALVIDAA_AMBILIGHT_V1/,/^# END ALVIDAA_AMBILIGHT_V1/d' \$H > \$N; sh -n \$N; mv \$N \$H
        fi"
    edit_tiles remove
    "$tv" "rm -rf $D $ICON /tmp/alvidaa-ambilight.log*; sync; echo 'uninstalled (backups kept: $HOOK.pre-ambilight, $APPS.bak-pre-ambilight)'"
    ;;
*) echo "usage: TV_HOST=<ip> $0 build|install|status|uninstall" >&2; exit 2 ;;
esac
