# Native settings phase 2: implemented delta and current adapter contract

This is the **delta from the first settings handoff**, including the independently
reviewed ownership bug fix. It is offline-tested C++/FMTV2 code, not device-qualified
firmware parity. This document supersedes the first handoff's workflow coverage,
PIN/network recipes and suspend/close lifetime discussion.

## Implemented beyond the first candidate

| Workflow | Native implementation | Explicit limits |
| --- | --- | --- |
| Input locks | Firmware-source list, lock/unlock confirmation, fresh token-set update preserving unrelated locks | Only independently qualified uppercase source tokens; source ownership and parental/hotel authorization remain adapter checks |
| PIN change | Abstract challenge UI and scoped-grant flow, new/repeated PIN entry, masked review; tested with a synthetic oracle only | Backend comparison exists, but scope/verdict correlation is unqualified. Concrete transport refuses PIN. No saved-PIN reads, local old-PIN comparisons, recovery, or fabricated grant |
| Bluetooth | Discovery, device list, pair/connect/disconnect, forget, enable/disable, explicit numeric comparison consent | Profiles 1–5 and 7, stable device states 0/1/2; bundled remote excluded from device actions |
| Manual tuning | Australian DVB-T firmware channel selector, review, source-admission barrier, network/operator setup, channel-number setter, manual-start recipe | Requires confirmed AUS/DVB-T source 11; no guessed frequency units, satellite/cable or ISDB applicability |
| Automatic tuning | Review of current Australian terrestrial configuration, source-admission barrier, operator setup and automatic-start recipe | Configured Australian DVB-T only; not a full regional installation wizard, CLM/FVP, satellite, cable or operator editor |
| Channel editing | Service list, lock/unlock; additional supported skip/favourite operations by broadcast standard | DVB: lock only. ISDB: lock/skip. ATSC: lock/skip/favourite. No deletion, sorting, renumbering, DVB favourites or IP/OTT/FVP channel mutation |
| Wireless | Additional personally authenticated security variants; legacy WEP subset; security names in native selection | WEP only 5/13 printable ASCII; WPA-family passphrases 8..63; no EAP/enterprise, certificates, WPS, OWE, IPv6 configuration or 64-digit hex PSK |

There are now **62 fixed contract IDs**. Internal Bluetooth and channel-attribute
IDs are not exposed as duplicate top-level menu entries. The original nine
controls and their legacy adapter remain intact. New operations remain unavailable
without the qualified parent adapter; recipe existence does not enable hardware.
A full VIDAA replacement is still incomplete, particularly regional tuning setup,
broader channel editing, accessibility/localization and remaining system features.

## P1 ownership/cleanup correction

`Controller::suspend()`, `Shell::suspend()` and `Presentation::suspend()` now return
`bool`. `alvidaa_ui_suspend()` and `alvidaa_ui_close()` return `int`:

- False/0 means **retain ownership, graphics, the UI object, and adapter context**.
  The UI remains active/pollable. No outgoing action may proceed.
- Close refuses deletion while cancellation is unacknowledged. Continue polling
  the existing presentation and retry close after settlement; never null/free the
  pointer on refusal. NULL suspend/close succeeds.
- Home cannot leave settings while cancellation is unsettled. Back retries
  cancellation. All shell action dispatch is gated by pending settings work,
  including ReturnToTV, app/source launch and legacy setting writes. Checkpoint
  restoration cannot navigate around unresolved cleanup.
- External suspension retains the actual raster when rejected. Parent callers
  must check the result **before** releasing DirectFB/resources or handing off
  ownership. Presentation no longer has a void-result hole.
- Controller destruction no longer calls the adapter. Direct C++ owners must
  obtain successful suspend before destruction; known direct host-test owners do
  so. The C API enforces this precondition by retaining the object on close refusal.
  Adapter context must stay alive through successful close; no adapter callback
  may retain a pointer/reference to the controller, shell, request, or UI object.
- Parent-owned `native_replacement.cpp` and `emulator/display.c` call sites must
  check the new return statuses. Those shared entry files are not changed here.

This is a graceful lifecycle contract, not a solution to forced process death.
SIGKILL, crashes and lost model connection require the supervisor's independently
qualified operation ledger/recovery path. Do not enable persistent operations
until recovery is known. Never use reboot/reset as recovery.

## Extended typed snapshots and recipes

Existing `Adapter::read/submit/poll/cancel` remain nonblocking and retain their
freshness, ownership, consent, policy and resource requirements. New fields are
in `native_settings_contracts.hpp` and `native_settings_extended_types.hpp`.

For every extended request, execute both:

```cpp
validateRequest(request, freshSnapshot, monotonicMs);
recipe(request, steps, &freshSnapshot);
```

Require both results to be true. The snapshot argument is mandatory for extended
operations; the two-argument recipe form fails closed for them. Admission must
cover the whole operation, all barriers, rollback and supervisor recovery before
its first side effect. Returned steps are not authorization.

### Input-lock token set

`Snapshot.inputSources` contains verified `{id,label}` source identities;
`lockedSources` is the current complete comma-separated source-lock token set
split into tokens. Never construct it solely from visible physical inputs: OPAPP
and other entries must be preserved. `Request.target/enabled` expresses one desired
change. The recipe validates membership and token grammar, preserves unrelated
entries and writes `kilby.sl2.str.parental.lock.inputSource`. Parent must recheck
that the revision still covers the full lock set at execution time.

### PIN change and grant invalidation

**Authority correction:** the stock dialog compares stored secrets locally and
sends `["1", entered PIN]`. Static backend analysis independently demonstrates
parental PIN comparison, but this operation also changes unlock state, delegates
CAM requests, and returns action completion rather than an authentication verdict.
The recipe now records the correct literal prefix; production transport still
refuses PIN operations. The following describes the UI contract exercised by a
synthetic host oracle, not a proven firmware settings-authorization path. Safe
request scope and verdict correlation remain prerequisites to enabling it.

1. Native UI requests `PinConfirm` against an existing qualified vendor challenge.
   The parent's authoritative completion must match its generation and sequence.
2. Only after correlated successful settlement does the UI read `ChangePin`.
   Its snapshot must contain nonzero `authorization`, `authorizedGeneration` and
   `authorizedSequence` matching the completed PinConfirm, a qualified PIN length,
   fresh revision and short lease. This grant is scoped to **PIN change only**.
3. The UI collects and locally compares two **new** PIN entries. It never compares
   an entered old PIN against storage. Mismatch discards both new entries and
   revokes the grant. The final request carries grant identity and receipt scope.
4. Parent consumes the grant atomically, once, at submission; validates current
   ownership, policy, challenge/receipt and lease again; then executes the single
   `SecretString` write to `kilby.sl2.str.parental.lock.pin`. Observe completion,
   not an assumed successful setter return. Do not read the new stored PIN back.
5. New `Adapter::revoke(context, authorization)` must synchronously and idempotently
   invalidate the **local grant record**, without blocking on vendor I/O. It is
   required for ChangePin qualification. Cancel, Home, suspend, mismatch and stale
   submission clear local secrets and revoke held grants. The parent independently
   revokes on policy/ownership change, failed or stale challenge, and expiration.

PIN-change requests cannot create their own authorization. Firmware versions
whose PIN-change UI only checks a stored PIN locally must remain unqualified
unless a genuine usable vendor challenge/authorization path is established.
Successful authentication does not waive model policy or permanently unlock other
controls. PIN reset/recovery is not implemented.

### Bluetooth lists and challenge response

`Snapshot.bluetoothDevices` supplies current address/name/profile/state records.
TV Settings exposes a Bluetooth category directly below Network, with the existing Sound entry also available.
SDK profiles 1/2/3 are keyboard/mouse/combo, 4/5 are headphone/speaker,
and 7 is gamepad. Profile 6 is the bundled remote. States 0/1/2 are
unpaired/paired/connected. The list decoder accepts both the flat four-field
records and the stock SDK JSON device array.
A `BluetoothSelect` request must match `expectedState` exactly, because the same
`device.select([address])` action pairs, connects or disconnects according to state.
`BluetoothDelete` uses `device.delete([address])`; it is not silently substituted
for disconnect. Changes to state/profile/address or policy invalidate admission.

Discovery uses `bluetooth.search.start([])`; its cleanup recipe uses
`bluetooth.search.stop([])`. Enable/disable have their own zero-argument actions.
Their impact on other devices and owned resources must be admitted independently.

Pairing remains part of the outstanding select operation, not a second unscoped
request. Its read snapshot contains `challenge`, matching `challengeGeneration`
and `challengeSequence`, and exactly six decimal digits in `pairingCode`.
The native comparison dialog requires physical approval/rejection. The ephemeral
code is shown in the native raster but never put in view/status data or spoken
through the generic focus announcer. This is not a saved parental PIN.

New `Adapter::pairChoice(context, generation, sequence, challenge, accept)` must
validate and consume the current challenge once. It must not wait for pairing.
`bluetoothPairChoiceRecipe()` emits `bluetooth.pair.choose(["1" or "0"])`.
The original operation remains pending until observed settled completion. There
is no empty-code auto-accept path. Cancellation must reject outstanding prompts
and settle any accepted work; a search-stop action does not cancel pairing.

### Channel attributes preserve native argument types

`Snapshot.channels` provides native broadcast service UIDs, standard and current
attributes. Do not include IP/OTT/FVP rows in this broadcast mutation authority.
`ChannelAttributeSet` carries target, desired value and `ChannelAttribute`.
`StepType::StringThenIntegers` means action arguments are one string UID followed
by the two integers in `integerArguments`; do not stringify those integers.

The compiled mappings are:

- DVB lock: operation 16.
- ISDB skip/lock: operations 0/1.
- ATSC favourite/skip/lock: operations 0/1/2.

These are the wizard's **attribute operation identifiers**, not the similarly
named status-bit masks. Unknown combinations fail closed. Parent must observe
service-list update/result and refresh its native caches; UI selection is not
proof of a changed service.

### Australian DVB-T tuning stages

Only `TunerProfile::AustralianDvbt`, `country="AUS"`, `tunerSource=11` qualifies.
The parent must independently establish actual hardware/standard/country and the
configured terrestrial scan mode. `tuningChannels` comes from the firmware's
`kilby.sl2.vstr.get.dvbt.channel.number` list. No synthetic channel/frequency list
is generated. The manual request selects one of those exact strings.

A start recipe contains:

1. `StepType::SourceAdmission`, key `kilby.sl2.action.source.channel.search`.
   The executor supplies a unique current wall-clock-millisecond string argument,
   correlates it to this generation/request, and waits for positively observed
   native source/resource admission. **No subsequent step executes on timeout.**
   Recording/timeshift is not stopped or taken over by this UI.
2. Network/operator action with string arguments `["11", "-1", "200"]`: DVB-T,
   unspecified operator and the firmware's standard network selection for AUS.
3. Manual only: owned manual-dialog flag 1, tuner-info flag 1, then
   `kilby.sl2.str.current.dvbt.channel.number` set to the selected firmware string.
4. `channel.search.start`: manual `["1"]`; automatic `["0", "0", "0"]`.
   The latter excludes UK CLM/FVP/mute special arguments, not other countries by
   assumption. The form scans current admitted terrestrial configuration; it is
   not an implemented full country/operator/scan-mode installation wizard.

`operationCleanupRecipe(id, cancel, steps)` is explicit:

- Cancel includes `channel.search.stop([])`; normal completion does not.
- `AwaitScanStopped` requires observation of `channel.search.running == 0` scoped
  to this owned scan, not a generic old idle sample.
- Invoke `channel.search.finish([])` separately.
- `AwaitScanFinished` requires the qualified action/scan completion and resource
  settlement. The marker's key identifies the action being observed; it is **not**
  a request to read an action key as a scalar.
- Manual cleanup restores the two owned dialog/tuner-info flags to 0 only when
  admission established their prior idle state and exclusive ownership.

Stop/Finish do not prove a channel-database rollback. Parent qualification must
establish preservation/restoration of prior channel data and the semantics of
partial results. If that is unknown, the adapter must keep tuning unqualified.
Cleanup failure retains the pending/quarantined state and blocks ownership exits.
Satellite/cable, regional operator wizards, CI/CAM, CLM, analogue and non-AUS
terrestrial configurations remain outside these recipes.

### Additional wireless modes and corrected EAP default

The fixed SDK map supports personal-mode IDs 2/5 (WPA), 3/6 (WPA2), 8 (mixed),
9 (WPA3), 10 (WPA-SHA256), and 13 (WPA3/H2E), plus open 0 and WEP 1/4.
All extra modes beyond original 0/3/6 require membership in the independently
qualified `Snapshot.securityModes`; discoverability alone cannot enable them.
The native manual selector cycles only the fixed known modes allowed by that
snapshot. The builder still rejects enterprise 7/11 and OWE 12: differing UI/SDK
map conversions are not guessed.

**Correction to phase 1:** settings module `8433.js::setAuthMsg` selects EAP method
**4**, auth 0 and empty identity for non-enterprise connections. The recipe now
uses 4, not 0. WEP support is deliberately limited to 5/13 printable-ASCII keys;
WPA-family support remains 8..63 printable ASCII. Device-specific WPA3 support,
AP identity, active interface, rollback and credential policy remain admission
checks. No saved credential is fetched, and no SDK logger is executed.

## New source evidence and validation

The authorized archive remains the one fingerprinted in the first offline
findings note. New seams inspected read-only:

- SDK `setInputSourceLock`, `getInputSourceLock`; settings `4582.js` token-set update.
- `4074.js` / `2579.js`: write new PIN only after the confirmation stage. Native
  challenge/grant enforcement deliberately does not copy any saved-PIN validation.
- SDK Bluetooth constants, `ko` device-list parser, `changeBTDeviceStatus`,
  search start/stop, enable/disable, pair choice; `8287.js` explicit choice 1/0.
- `9893.js` antenna parameter setter and manual-start; settings `app.js`
  `setDVBTOperator` and automatic-start; SDK DVB-T=11, STANDARD=200, NetworkSet's
  number-to-string conversion and distinct scan Stop/Finish.
- `6468.js`, `121.js`, `5071.js` service-attribute argument ordering/constants.
- `8433.js` wireless security/EAP defaults and SDK security map.

`test_native_settings_workflows.py` now runs three host tests: original controller,
new `settings_tests/extended.cpp`, and native raster plus existing home smoke.
The new checks exercise recipes, stale state/domain rejection, grant receipt
matching/revocation, mismatched new PINs, pairing consent, native rendering of new
screens, secret-free checkpoints/announcements, country gates, cleanup stage
ordering and the reproduced Home/Back/suspend/close ownership regression.
All builds/state are unique directories in this isolated worktree.

No TV/LAN/network, canonical writes, vendor execution, startup hooks, partition
writes or commits were used. Existing OTA/reset/reboot prohibitions are unchanged.
Do not deliver compilation databases, caches, diagnostic logs or validation binaries.
