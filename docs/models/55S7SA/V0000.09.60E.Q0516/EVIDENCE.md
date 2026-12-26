# Evidence — 55S7SA / V0000.09.60E.Q0516

All claims below were observed on the reporting unit, 2026-12-26 (TV-browser
probes, read-only preflight, install log, root SSH session, boot logs).
Identifiers are redacted per repo policy (MAC, serial, DeviceId, LAN IP →
placeholders).

| Claim | Evidence | Source |
| --- | --- | --- |
| Fingerprint: `Hisense_GetFirmWareVersion`=V0000.09.60E.Q0516, `GetChipSetName`=MTK9618, `GetModelName`=55S7SAVS_01, `GetSerialType`=55S7SA, `GetRegion`=EU_A, `GetCountryCode`=CHE, `GetOSVersion`=U09.60, `GetApiVersion`=3.0.1, panel 3840*2160 | verified | live, TV-browser `fingerprint-full` |
| ModelInfo.ini: `Name = 55S7SA`, `SocModel = MTK9618`, `FamilyName = hisense_mt5870_linuxDB`, `SwVersion = V01.09.60E.Q0516`; opkg packages `Architecture: mtk9618`, `CodeBranch: all-VIDAA_U96_MT9618_EUAU_MP_20260408` | verified | live, `hiutils.fileRead` |
| Kernel: `Linux version 5.4.302 … #1 SMP PREEMPT Sat May 16 01:52:58 CST 2026` (aarch64 build), userland 32-bit ARM (a statically linked ARMv7 Dropbear executes) | verified | live |
| Browser: Chromium 111, UA `… Chrome/111.0.0.0 SurfMaster/6.1.0 …`, `navigator.platform = Linux aarch64` | verified | live |
| Bridge: 95 `Hisense_*` functions, no `WebSDK_*`; `vowOS.service.syncExecute` and `HiUtils_createRequest` present; `wss://localhost:9888` opens; `http://localhost:9009` answers `{"ret":false,"msg":"service register failed",…,"sdkVersion":"1.5.0"}` | verified | live |
| SSDP `:3366` `dd.xml` is a stub (no `transport_protocol`, `modelName` 55S7SA); DIAL Application-URL on `:3367`; open TCP 3366/3367/4635/7000/11669/11679/16669/36669 | verified | live port scan |
| Mounts: `/` and `/application` `erofs ro`; `/APPS`, `/var/local`, `/OAD`, `/data` `ext4 rw,nosuid`; SELinux `enforce=0` | verified | live `hiutils.fileRead` / root shell |
| `hiutils.fileRead` traversal with one-element array path: `["../proc/uptime"]`, `["../proc/version"]`, `["../proc/mounts"]`, `["ModelInfo.ini"]`, `["pkgs/opkgmeta/status"]`, `["…/services/serviceList.json"]` all `ret:true` | verified | live preflight |
| FaaS tree: `pkgs/tv.vidaa.jsservice.basic/CHA/functions/fetch/` = EISDIR, `fetchfile.js` readable; `pkgs/tv.vidaa.jsservice.system/CHA/functions/fetch` = ENOENT | verified | live preflight |
| Stock `serviceList.json` = `ipchandler`, `tvinfo`, `hiutils` (autoStart true) and `fetcher` (autoStart false) | verified | live preflight |
| `basic/fetcher` `fetchFile` writes: `sw2.js` → `…/CHA/functions/fetch/sw2.js` and `installer.ipk` → `/APPS/installer.ipk`, both `ret:true "download finished"` (uid 314); `sw2.js` read back and contains `superwatch_socket` | verified | install page log |
| Superwatch `90:83:90;re.installer` → `90:0`; `91:82:91;/APPS/installer.ipk;re.installer;` → `91:0` | verified | install page log |
| `postinst` identity: `Uid: 0 0 0 0`, `Gid: 0 0 0 0`, `CapEff: 0000003fffffffff`; IPK `Architecture: mtk9618` | verified | `/APPS/.re_sshd/installer_log.txt` |
| Dropbear started from the postinst on `0.0.0.0:8008` (`:1F48` LISTEN in `/proc/net/tcp`); key-only (password auth compiled out); `ACCEPT tcp dpt:8008` at the head of `FIREWALL_IN_EULAON` and `INPUT` | verified | installer log, root shell |
| Root SSH: `ssh -p 8008 -i <key> root@<tv-ip>` → `uid=0(root)`, `CapEff: 0000003fffffffff`; `/` still `erofs ro` | verified | live |
| Boot persistence entry: `{"id":"re_sshd","autoStart":true,"isKeepAlive":false}` in `serviceList.json` (pristine copy `serviceList.json.pristine`, md5 `8ad68a4ddc0afee959ec651391a165e4`); service dir `re_sshd` owned 314:314 | verified | root shell |
| Cold boot 1 (`/sbin/reboot`): `/tmp/re_sshd_boot.log`: `13:30:56.169Z re_sshd start pid=2844 uid=314` → `13:31:16.300Z attempt 1 uninstall=[90:0] install=[91:0]` → `13:31:21.304Z ARMED: dropbear up`; SSH as uid 0 confirmed; postinst re-ran as uid 0 | verified | boot log |
| Cold boot 2: same sequence — `13:37:20.248Z re_sshd start pid=2813 uid=314` → `13:37:41.217Z attempt 1 uninstall=[90:0] install=[91:0]` → `13:37:46.221Z ARMED: dropbear up`; installer log `pid=5363`; listener on `:8008` (`:1F48` LISTEN in `/proc/net/tcp`); `ACCEPT tcp dpt:8008` in `INPUT` and `FIREWALL_IN_EULAON`; `/` and `/application` still `erofs ro`; SELinux `enforce=0` | verified | boot log, root shell (re-check 15:03 CET) |
| Key-only auth: `ssh -o PubkeyAuthentication=no -o PreferredAuthentications=password,keyboard-interactive root@<tv-ip>` → `Permission denied (publickey)` | verified | live |
| OTA state (stock): `/OAD/AppUpgradeSwitch.json` `upgradeFlag "0"`, `resetFlag "0"`; `/var/local/nightupdate.ini` `dcm_update=0`, `dcm_standby_update=0` | verified | root shell |
