// Semantic decoding only: these codes are not interchangeable transports.
const EVIDENCE = Object.freeze({
  'linux-evdev': Object.freeze({class:'model-input-observation', source:'Hisense Consumer Control mapping; docs/REMOTE-KEYS.md'}),
  'embedded-sdk': Object.freeze({class:'exact-firmware-static', source:'sdk.js KEYMAP', firmware:'V0000.09.61B.Q0721', sha256:'4f276c6ea5b6a5fd7aae11d9e8872c1c619be1e723a2e5ee02fc7f54ae3d916d'}),
  'native-appmanager': Object.freeze({class:'exact-firmware-static', source:'SystemUI native symbol conversion and AppManager KeySet consumers', firmware:'V0000.09.61B.Q0721', sha256:'8cbc8eeb7a1090e9cfbe6b09bf8505722db4be5bf935ddd1e05a80d2d49c03a8'}),
  'vendor-inputkeyevent': Object.freeze({class:'model-utility-observation', source:'app_key_map.ini/apm-hotkey.ini; docs/REMOTE-KEYS.md'}),
});
const MAPS = Object.freeze({
  'linux-evdev': Object.freeze({102:'home',105:'left',103:'up',106:'right',108:'down',158:'back',79:'source',28:'ok',96:'ok',352:'ok'}),
  'embedded-sdk': Object.freeze({13:'ok',36:'home',547:'launcher',610:'keypad-input',37:'left',38:'up',39:'right',40:'down',8:'back',505:'source',411:'volume-up',412:'volume-down',413:'mute',
    752:'dedicated-cellcomtv',753:'dedicated-kantv',754:'dedicated-hulu',755:'dedicated-espnplus',756:'dedicated-paramountplus',757:'dedicated-starplus'}),
  'native-appmanager': Object.freeze({0xf000:'left',0xf001:'right',0xf002:'up',0xf003:'down',0xf00b:'ok',0xf048:'back'}),
  'vendor-inputkeyevent': Object.freeze({f005:'home',f000:'left',f001:'right',f002:'up',f003:'down',f00b:'ok',f068:'source'}),
});
// Exact-model SDK constants observed in the private source at char32391+.
// This blocked list is not an allow-list: no other code is certified neutral.
const BLOCKED_REMAP_CATALOG=Object.freeze({domain:'embedded-sdk',evidence:EVIDENCE['embedded-sdk'],
  constants:Object.freeze({752:'CELLCOMTV',753:'KANTV',754:'HULU',755:'ESPNPLUS',756:'PARAMOUNTPLUS',757:'STARPLUS'}),
  otherCodes:'not-certified-neutral',externalRemapping:'unsupported'});

/** @typedef {'linux-evdev'|'embedded-sdk'|'native-appmanager'|'vendor-inputkeyevent'} KeyDomain */
/** @typedef {'down'|'repeat'|'up'} KeyPhase */
/** Decode an explicitly tagged domain. Never injects or acknowledges a key. */
function decodeKey({domain,code,phase}) {
  if (typeof domain !== 'string' || !Object.hasOwn(MAPS,domain)) throw new TypeError('Explicit known key domain required');
  if (!['down','repeat','up'].includes(phase)) throw new TypeError('Explicit normalized key phase required');
  if (domain === 'vendor-inputkeyevent') {
    if (typeof code !== 'string' || !/^[0-9a-f]{4}$/i.test(code)) throw new TypeError('Vendor key requires a four-digit hexadecimal string');
    code = code.toLowerCase();
  } else if (!Number.isSafeInteger(code) || code < 0) throw new TypeError('Numeric key code required for this domain');
  if (domain === 'native-appmanager' && code > 0xffffffff) throw new TypeError('Native symbol requires an unsigned 32-bit integer');
  return Object.freeze({domain,code,phase,key:MAPS[domain][code]||'unknown',known:Object.hasOwn(MAPS[domain],code),evidence:EVIDENCE[domain],
    remapSafety:domain==='embedded-sdk'&&Object.hasOwn(BLOCKED_REMAP_CATALOG.constants,code)?'blocked':'not-certified'});
}

/** Classify raw CSP key+4/type and key+0xc/flags only. No dispatch or ACK policy. */
function decodeNativeKeyPhase({domain,type,flags}={}) {
  if (domain !== 'native-appmanager') throw new TypeError('Explicit native-appmanager domain required');
  if (![type,flags].every(value=>Number.isSafeInteger(value)&&value>=0&&value<=0xffffffff))
    throw new TypeError('Native type and flags require unsigned 32-bit integers');
  const phase=type===1?(flags&0x400?'repeat':'down'):type===2?'up':'unknown';
  return Object.freeze({domain,type,flags,phase,known:phase!=='unknown',evidence:EVIDENCE[domain]});
}

module.exports = {decodeKey,decodeNativeKeyPhase,KEY_EVIDENCE:EVIDENCE,BLOCKED_REMAP_CATALOG};
