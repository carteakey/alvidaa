# 55A56FEVS V0000.06.12K.N1213 — modding notes

## Launcher (Lane 1, no root)

1. Source the legacy MQTT client cert (`rcm_certchain_pem.cer` +
   `rcm_pem_privkey.pkcs8`) — see [README.md](README.md#mqtt-pairing--works-legacy-2018-profile)
   for where — and place both in `server/keys/`.
2. Skip `pair.py` (it will connect on the `legacy` profile and get a PIN
   accepted, but no token ever arrives — harmless dead end on this
   firmware, not a bug in the script). Run the server directly:
   ```sh
   cd server && ./venv/bin/python vidaa_server.py <tv-ip> <port>
   ```
   It falls back to the same static `hisenseservice`/`multimqttservice`
   login automatically when `server/keys/tokens.json` doesn't exist.
3. Open `http://<server-ip>:<port>/` in the TV browser. The canvas
   launcher renders.
4. **No self-install.** The `+ INSTALL AS APP` tile does not appear —
   `detectBridge()` finds neither `HiUtils_createRequest` nor
   `Hisense_installApp`. See [README.md](README.md#self-install--install-as-app--blocked-same-symptom-as-vs1165ud1)
   for the full investigation (`WebSDK_createFileRequest` is present but
   returns an empty string for every `fileRead`, independent of page
   origin). Until a working install bridge is found for this generation,
   open the server URL manually each session (bookmark it on the TV
   browser if supported) instead of relying on the native app tile.

## Root

Not attempted. No findings to report.

## Teardown

Nothing was written to the TV. Stop `vidaa_server.py` / the static HTTP
file server on the PC to fully revert; no TV-side state to clean up.
