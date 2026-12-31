# 43Q70QEVS V0000.09.60A.Q0602 (43Q70QEVS) — modding notes

This is an MTK9618 unit with an aarch64 kernel and a 32-bit ARM userland. The root lane and its vendor-managed boot persistence worked; the DirectFB route tested here did not. Keep the line between device behaviour and working artifacts: no IPK, helper, Dropbear binary, key or vendor JS belongs in a model report.

## Reuse on this build

- **Lane 3 stock bundle:** `/APPS/pkgs/tv.vidaa.app.operationui/CHB/apps/launcher/js/app.js` matches the existing `65a85qevs` profile's pinned MD5 and SHA-256. Both `free-my-tv-75u8qtuk` and `tvos` candidates were built against that stock hash and installed with `--force --no-watcher`. A dedicated `43Q70QEVS` profile would remove the `--force`; that is a launcher-tool change, not part of this report.
- **No watcher on this unit:** there is no bridge watcher configuration, so `--no-watcher` reflects the runtime, not a preference. Nothing on this TV will bounce the native Home back to the canvas launcher.
- **Basic package channel is `CHA`:** the service directory and `serviceList.json` that worked were under `/APPS/pkgs/tv.vidaa.jsservice.basic/CHA/`, and the FaaS fetch write also succeeded through the `current` path. Do not copy a channel path from another model without checking it; the `65Q70QEVS_0002` guide found its active directory literally named `current`.
- **Service directory needs `package.json`:** the manager silently drops a service without it (also reported on `55U65QEVS` and `65Q70QEVS_0002`). The entry used by `alvidaa_rearm` was `autoStart: true`, `isKeepAlive: true` in the `serviceList.json` JSON array.
- **Firewall state is RAM-only:** the postinst must re-add the 2222 ACCEPT rule to both `INPUT` and `FIREWALL_IN_EULAON` on each re-arm. The service re-installs the package when it sees no listener on 2222.
- **Root shell tools:** `id`, `uname` and similar commands were not on the non-root PATH; `/usr/local/bin/busybox` was used for those checks.

## DirectFB blocker to save the next tester

On this unit the v4.3 native launcher auto-probed as `auto-systemui`, passed its doctor, then failed before the first frame at the model-service health check (`broker-failed`). The stock SystemUI had been stopped and the UI had registered and received focus before that. `--replacement-service-check` returned `-1` both for the default KMQ setting and with `kimodelrpc` forced; only `libcsp-kmq-r2tcp.so` is present. The trial did not persist: a reboot restored the stock UI and `/APPS/alvidaa` was absent. Check the model-service path before spending more time on the bundle itself.

## Cautions

- Keep a pristine `serviceList.json` copy outside the edited directory. Removal is: restore it, remove the service directory, remove the staged IPK/helper, stop Dropbear, drop the firewall rules and remove `re.installer`. The root teardown is documented in the [README](README.md#teardown) and was not exercised end-to-end here.
- Keep the stock `app.js` backup and clear both JS caches when restoring it; do not restore stale compiled cache files over the stock bundle.
- Pairing was not needed for the root or Lane 3 results. A pre-existing Sidee session worked after token refresh, but a fresh PIN pairing was not repeated.
