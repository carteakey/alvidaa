# Root Test Sequence for 55A60QUV V0000.09.60L.Q0623

## Current status
- Traversal read works ✓
- Traversal write is BLOCKED ✗
- Message: "hook write failed: client request permission check error, please check app config"

## Identified cause
Firmware 09.60L.Q0623 (MTK9603) blocks writes to sensitive paths through `HiUtils_createRequest`.

## Sequential tests

### Test 1: Check different write paths
```javascript
// Try different paths to bypass the app config check
var testPaths = [
  "../var/local/otaTest.sh",
  "/var/local/otaTest.sh",
  "./otaTest.sh",
  "../tmp/otaTest.sh",
  "/tmp/otaTest.sh"
];

for (var path of testPaths) {
  var r = HiUtils_createRequest("fileWrite", {
    path: path,
    mode: 6,
    writedata: "#!/bin/sh\necho test"
  });
  console.log(path, ":", r?.ret, r?.msg);
}
```

### Test 2: Check whether `fileRead` works with `../`
```javascript
// Confirm that reading works
var r = HiUtils_createRequest("fileRead", { path: "../etc/passwd", mode: 6 });
if (r?.ret && r?.msg?.indexOf("root:") === 0) {
  console.log("Traversal read CONFIRMED");
}
```

### Test 3: Check permissions of the current app
```javascript
// Check whether the app has specific permissions
var r = HiUtils_createRequest("getAppInfo", {});
console.log("App info:", r);
```

### Test 4: Check runtime environment variables
```javascript
// Check the runtime environment
console.log("User Agent:", navigator.userAgent);
console.log("App ID:", window.vowOS?.app?.getAppId?.());
```

### Test 5: Check for an alternative API
```javascript
// Check whether WebSDK_createFileRequest is available
if (typeof WebSDK_createFileRequest !== 'undefined') {
  console.log("WebSDK_createFileRequest AVAILABLE");
}
```

## Comparison

### 50A51HUV (09.01O.P0813 — MTK9602)
- Traversal: ✅ Read and write work
- Hook installed: ✅

### 55A60QUV (09.60L.Q0623 — MTK9603)
- Traversal: ✅ Read works
- Traversal: ❌ Write is blocked
- Hook: ❌ Installation fails

## Possible causes

1. **Security patch in the MTK9603 SoC**: MTK9603 firmware may include a patch that blocks `fileWrite` from an app.
2. **Updated app manifest**: The browser launcher may have additional restrictions.
3. **SELinux/app policy**: Policies may differ between SoCs.

## Further tests

### Test 6: Check sensitive files via read
```javascript
// Check which files can be read through traversal
var paths = [
  "../etc/passwd",
  "../etc/shadow",
  "../var/local/otaTest.sh",
  "../APPS/pkgs/appinfo.json",
  "../vendor/tvconfig/directfbrc"
];

paths.forEach(p => {
  var r = HiUtils_createRequest("fileRead", { path: p, mode: 6 });
  console.log(p + ":", r?.ret ? "READ OK" : "READ FAIL", r?.msg?.substring(0, 100));
});
```

### Test 7: Investigate the local bridge
`MOONLIGHT.md` mentions that the browser process opens:
- `/basic/lib/directfb/directfb-1.4-0`
- `/dev/fb0`, `/dev/fb1`, `/dev/fusion0`, `/dev/mali0`

There may be an alternative path through these devices or the local bridge (ports 9009/9888).

## Search suggestion

Check for explicit differences between MTK9602 and MTK9603 in:
- SELinux settings
- App manifest policies
- Bridge device drivers

---

**Status**: Investigating alternatives to traversal writes or other root methods
