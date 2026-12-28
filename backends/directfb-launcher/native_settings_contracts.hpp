// SPDX-License-Identifier: MIT
#pragma once
#include "native_settings.hpp"
#include "native_settings_extended_types.hpp"
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <limits>
namespace native_settings {
// Stable IDs, not vendor-key strings, cross the UI/integration boundary.
enum class Category { Picture, Sound, Network, Channels, Parental, Inputs, Accessibility, System, Support, Bluetooth };
enum class Contract : unsigned {
 Volume, Mute, Balance, HeadphoneVolume, LipSync, Backlight, Brightness, Contrast, Sharpness,
 Colour, Tint, ColourSpace, Gamma, SoundMode, DigitalAudioOut, DigitalAudioDelay,
 CecControl, CecAutoPowerOff, CecAutoPowerOn, TvAutoPowerOn,
 Subtitles, SubtitleEnabled, SubtitleLanguage, AudioDescriptionMix, AudioDescriptionVolume,
 HighContrast, VoiceGuide, VoiceRate, VoicePitch, VoiceVolume,
 OsdLanguage, TimeFormat, DateFormat, TimeZone, TimeZoneSync, AutoSleep,
 ParentalAge, BlockUnrated, AgeRelated,
 NetworkStatus, NetworkAddress, NetworkScan, WiredDhcp, WiredStatic, WifiConnect,
 ManualTune, AutoTune, PinConfirm, ChangePin, InputLocks, ChannelEdit, Bluetooth,
 About, SoftwareUpdate, FactoryReset, WirelessMode, PictureMode, BluetoothSelect, BluetoothDelete, BluetoothEnable, BluetoothDisable, ChannelAttributeSet,
 ColourTemperature, AspectRatio, AdaptiveContrast, NoiseReduction, DigitalNoiseReduction, LocalDimming, LowBlueLight, Overscan,
 SurroundSound, DialogClarity, BassBoost, TruVolume, HdmiEarc, GameMode, InstantGameResponse,
 AudioOutput, DolbyAtmos, WallMountSound, ResetSound,
 HdmiFormat, HdmiDynamicRange, UltraSmoothMotion, ClearMotion, ResetPicture,
 ParentalLock, DaylightSaving, SleepTimer, NoSignalAutoStandby, FastPowerOn, PowerOnMode, PowerIndicator, MenuTimeout, ScreenSaverTime, AudioOnly,
 Eq5Band120Hz, Eq5Band500Hz, Eq5Band1k5Hz, Eq5Band5kHz, Eq5Band10kHz,
 Eq7Band100Hz, Eq7Band250Hz, Eq7Band600Hz, Eq7Band1kHz, Eq7Band2k5Hz, Eq7Band6kHz, Eq7Band10kHz, ResetEqualizer,
 Wb2ptROffset, Wb2ptGOffset, Wb2ptBOffset, Wb2ptRGain, Wb2ptGGain, Wb2ptBGain, ResetWhiteBalance2pt,
 Wb20ptEnable, Wb20ptLevel, Wb20ptRed, Wb20ptGreen, Wb20ptBlue, ResetWhiteBalance20pt,
 Wb10ptEnable, Wb10ptLevel, Wb10ptRed, Wb10ptGreen, Wb10ptBlue, ResetWhiteBalance10pt,
 ColorTunerColor, ColorTunerHue, ColorTunerSat, ColorTunerLuma, ResetColorTuner,
 InputRename, Count
};
enum class Kind { Scalar, ReadOnly, Workflow, Prohibited, Unqualified };
struct Descriptor { Contract id; Category category; const char* label; Kind kind; const char* key; const char* evidence; int legacy; };
inline const std::vector<Descriptor>& descriptors() {
 static const std::vector<Descriptor> d={
#define SC(id,cat,label,key,fn) {Contract::id,Category::cat,label,Kind::Scalar,key,fn,-1}
#define OLD(id,cat,label,n) {Contract::id,Category::cat,label,Kind::Scalar,controls[n].key,"existing SDK scalar contract",n}
 OLD(Volume,Sound,"Volume",0),OLD(Mute,Sound,"Mute",1),
 SC(AudioOutput,Sound,"Audio output","kilby.sl2.i32.sound.speaker.arc.mode","setAudioOutput"),
 SC(SoundMode,Sound,"Sound mode","kilby.sl2.i32.sound.enum.adjust","setSoundMode"),
 OLD(Balance,Sound,"Balance",2),OLD(HeadphoneVolume,Sound,"Headphone volume",3),OLD(LipSync,Sound,"Lip sync",4),
 SC(DigitalAudioOut,Sound,"Digital audio output","kilby.sl2.i32.sound.spdif.mode","setDigitalAudioOut"),
 SC(DigitalAudioDelay,Sound,"Digital audio delay","kilby.sl2.i32.sound.spdif.delay.time","setDigitalAudioDelay: 0..25"),
 SC(DolbyAtmos,Sound,"Dolby Atmos","kilby.sl2.i32.sound.dolby.atmos","setDolbyAtmos"),
 SC(WallMountSound,Sound,"Wall mount setup","kilby.sl2.i32.sound.wallmount","setWallMountSetup"),
 SC(SurroundSound,Sound,"Surround sound","kilby.sl2.i32.sound.dts.surround.sound","setDtsSurroundSound"),
 SC(DialogClarity,Sound,"Dialogue clarity","kilby.sl2.i32.sound.dts.dialog.clarity","setDtsDialogClarity"),
 SC(BassBoost,Sound,"Bass boost","kilby.sl2.i32.sound.dts.bass.boost","setDtsBassBoost"),
 SC(TruVolume,Sound,"TruVolume","kilby.sl2.i32.sound.dts.tru.volume","setDtsTruVolume"),
 SC(HdmiEarc,Sound,"HDMI eARC","kilby.sl2.i32.sound.earc.switch.value","setEarcSwitch"),
 SC(Eq5Band120Hz,Sound,"Equalizer 120 Hz","kilby.sl2.i32.sound.equalizer.freq.120hz","setEqualizerFreq120Hz"),
 SC(Eq5Band500Hz,Sound,"Equalizer 500 Hz","kilby.sl2.i32.sound.equalizer.freq.500hz","setEqualizerFreq500Hz"),
 SC(Eq5Band1k5Hz,Sound,"Equalizer 1.5 kHz","kilby.sl2.i32.sound.equalizer.freq.1k5hz","setEqualizerFreq1k5Hz"),
 SC(Eq5Band5kHz,Sound,"Equalizer 5 kHz","kilby.sl2.i32.sound.equalizer.freq.5khz","setEqualizerFreq5kHz"),
 SC(Eq5Band10kHz,Sound,"Equalizer 10 kHz","kilby.sl2.i32.sound.equalizer.freq.10khz","setEqualizerFreq10kHz"),
 SC(Eq7Band100Hz,Sound,"Equalizer 100 Hz","kilby.sl2.i32.sound.equalizer.freq.100hz","setEqualizerFreq100Hz"),
 SC(Eq7Band250Hz,Sound,"Equalizer 250 Hz","kilby.sl2.i32.sound.equalizer.freq.250hz","setEqualizerFreq250Hz"),
 SC(Eq7Band600Hz,Sound,"Equalizer 600 Hz","kilby.sl2.i32.sound.equalizer.freq.600hz","setEqualizerFreq600Hz"),
 SC(Eq7Band1kHz,Sound,"Equalizer 1 kHz","kilby.sl2.i32.sound.equalizer.freq.1khz","setEqualizerFreq1kHz"),
 SC(Eq7Band2k5Hz,Sound,"Equalizer 2.5 kHz","kilby.sl2.i32.sound.equalizer.freq.2k5hz","setEqualizerFreq2k5Hz"),
 SC(Eq7Band6kHz,Sound,"Equalizer 6 kHz","kilby.sl2.i32.sound.equalizer.freq.6khz","setEqualizerFreq6kHz"),
 SC(Eq7Band10kHz,Sound,"Equalizer 10 kHz","kilby.sl2.i32.sound.equalizer.freq.10khz","setEqualizerFreq10kHz"),
 {Contract::ResetEqualizer,Category::Sound,"Reset equalizer",Kind::Workflow,"kilby.sl2.action.sound.reset.equalizer","resetEqualizer: []",-1},
 {Contract::ResetSound,Category::Sound,"Reset sound settings",Kind::Workflow,"kilby.sl2.action.sound.setting.reset","resetAudioSettings: []",-1},
 {Contract::PictureMode,Category::Picture,"Picture mode",Kind::Scalar,"kilby.sl2.i32.video.enum.picture.adjustment","setPictureMode: action.video.set.picture.adjustment [value,1,1]",-1},
 OLD(Backlight,Picture,"Backlight",5),OLD(Brightness,Picture,"Brightness",6),OLD(Contrast,Picture,"Contrast",7),OLD(Sharpness,Picture,"Sharpness",8),
 SC(Colour,Picture,"Colour intensity","kilby.sl2.i32.video.colour.intensity","setPQColor"),
 SC(Tint,Picture,"Tint","kilby.sl2.i32.video.hue","setTint"),
 SC(ColourTemperature,Picture,"Colour temperature","kilby.sl2.i32.video.enum.colour.temperature","setColorTemperature"),
 SC(AspectRatio,Picture,"Aspect ratio","kilby.sl2.i32.video.format","setAspectRatio"),
 SC(AdaptiveContrast,Picture,"Adaptive contrast","kilby.sl2.i32.video.dynamic.contrast","setAdaptiveContrast"),
 SC(NoiseReduction,Picture,"Noise reduction","kilby.sl2.i32.video.enum.dnc","setNoiseReduction"),
 SC(DigitalNoiseReduction,Picture,"MPEG noise reduction","kilby.sl2.i32.video.enum.mpeg.nc","setMpegNoiseReduction"),
 SC(ColourSpace,Picture,"Colour space","kilby.sl2.i32.video.color.space","setColorSpace"),
 SC(Gamma,Picture,"HDMI gamma","kilby.sl2.i32.video.gamma","setHdmiGammaAdjustment"),
 SC(HdmiFormat,Picture,"HDMI format","kilby.sl2.i32.video.enum.hdmi.signal.format","setHdmiFormat"),
 SC(HdmiDynamicRange,Picture,"HDMI dynamic range","kilby.sl2.i32.video.hdmi.range","setHdmiDynamicRange"),
 SC(UltraSmoothMotion,Picture,"Ultra smooth motion","kilby.sl2.i32.video.enum.memc","setSmoothMotion"),
 SC(ClearMotion,Picture,"Clear motion","kilby.sl2.i32.video.motion.clearness","setMotionClearness"),
 SC(LocalDimming,Picture,"Local dimming","kilby.sl2.i32.video.autodimming.video","setLocalDimming"),
 SC(LowBlueLight,Picture,"Low blue light","kilby.sl2.i32.video.enum.low.blue.light.level","setLowBlueLight"),
 SC(Overscan,Picture,"Overscan","kilby.sl2.i32.video.overscan","setOverscan"),
 SC(GameMode,Picture,"Game mode","kilby.sl2.i32.video.game.mode","setGameMode"),
 SC(InstantGameResponse,Picture,"Instant game response","kilby.sl2.i32.video.enum.instant.game.response","setInstantGameResponse"),
 SC(Wb2ptROffset,Picture,"White balance 2pt R-offset","kilby.sl2.i32.video.roffset","setWhiteBalance2ptROffset"),
 SC(Wb2ptGOffset,Picture,"White balance 2pt G-offset","kilby.sl2.i32.video.goffset","setWhiteBalance2ptGOffset"),
 SC(Wb2ptBOffset,Picture,"White balance 2pt B-offset","kilby.sl2.i32.video.boffset","setWhiteBalance2ptBOffset"),
 SC(Wb2ptRGain,Picture,"White balance 2pt R-gain","kilby.sl2.i32.video.rgain","setWhiteBalance2ptRGain"),
 SC(Wb2ptGGain,Picture,"White balance 2pt G-gain","kilby.sl2.i32.video.ggain","setWhiteBalance2ptGGain"),
 SC(Wb2ptBGain,Picture,"White balance 2pt B-gain","kilby.sl2.i32.video.bgain","setWhiteBalance2ptBGain"),
 {Contract::ResetWhiteBalance2pt,Category::Picture,"Reset 2-point white balance",Kind::Workflow,"kilby.sl2.action.video.reset.2point.white.balance","resetWhiteBalance2pt: []",-1},
 SC(Wb20ptEnable,Picture,"20-point white balance","kilby.sl2.i32.video.20point.wb.enable","setWb20ptEnable"),
 SC(Wb20ptLevel,Picture,"20-point WB level","kilby.sl2.i32.video.20point.wb.level","setWb20ptLevel"),
 SC(Wb20ptRed,Picture,"20-point WB red","kilby.sl2.i32.video.20point.wb.red","setWb20ptRed"),
 SC(Wb20ptGreen,Picture,"20-point WB green","kilby.sl2.i32.video.20point.wb.green","setWb20ptGreen"),
 SC(Wb20ptBlue,Picture,"20-point WB blue","kilby.sl2.i32.video.20point.wb.blue","setWb20ptBlue"),
 {Contract::ResetWhiteBalance20pt,Category::Picture,"Reset 20-point white balance",Kind::Workflow,"kilby.sl2.action.video.reset.20point.white.balance","resetWhiteBalance20pt: []",-1},
 SC(Wb10ptEnable,Picture,"10-point white balance","kilby.sl2.i32.video.10point.wb.enable","setWb10ptEnable"),
 SC(Wb10ptLevel,Picture,"10-point WB level","kilby.sl2.i32.video.10point.wb.level","setWb10ptLevel"),
 SC(Wb10ptRed,Picture,"10-point WB red","kilby.sl2.i32.video.10point.wb.red","setWb10ptRed"),
 SC(Wb10ptGreen,Picture,"10-point WB green","kilby.sl2.i32.video.10point.wb.green","setWb10ptGreen"),
 SC(Wb10ptBlue,Picture,"10-point WB blue","kilby.sl2.i32.video.10point.wb.blue","setWb10ptBlue"),
 {Contract::ResetWhiteBalance10pt,Category::Picture,"Reset 10-point white balance",Kind::Workflow,"kilby.sl2.action.video.reset.10point.white.balance","resetWhiteBalance10pt: []",-1},
 SC(ColorTunerColor,Picture,"Color tuner colour","kilby.sl2.i32.video.color.tuner","setColorTuner"),
 SC(ColorTunerHue,Picture,"Color tuner hue","kilby.sl2.i32.video.color.tuner.hue","setColorTunerHue"),
 SC(ColorTunerSat,Picture,"Color tuner saturation","kilby.sl2.i32.video.color.tuner.sat","setColorTunerSat"),
 SC(ColorTunerLuma,Picture,"Color tuner brightness","kilby.sl2.i32.video.color.tuner.luma","setColorTunerLuma"),
 {Contract::ResetColorTuner,Category::Picture,"Reset color tuner",Kind::Workflow,"kilby.sl2.action.video.reset.colour.tuner","resetColorTuner: []",-1},
 {Contract::ResetPicture,Category::Picture,"Reset picture settings",Kind::Workflow,"kilby.sl2.action.video.reset.picture.settings","resetDefaultPictureSettings: [1]",-1},
 SC(CecControl,Inputs,"HDMI-CEC control","kilby.sl2.i32.cec.functionality","setCecControl"),
 SC(CecAutoPowerOff,Inputs,"CEC device auto power off","kilby.sl2.i32.cec.remote.standby","setCecAutoPowerOff"),
 SC(CecAutoPowerOn,Inputs,"CEC device auto power on","kilby.sl2.i32.cec.device.autoon","setCecAutoPowerOn"),
 SC(TvAutoPowerOn,Inputs,"CEC TV auto power on","kilby.sl2.i32.cec.remote.tv","setTvAutoPowerOn"),
 SC(Subtitles,Accessibility,"Subtitles","kilby.sl2.i32.basic.settings.enum.dvb.mode.subtitle","setSubtitleStatus"),
 SC(SubtitleEnabled,Accessibility,"Subtitle enabled","kilby.sl2.i32.basic.settings.enum.dvb.subtitle.enabled","setSubtitleEnabled"),
 SC(SubtitleLanguage,Accessibility,"Preferred subtitle language","kilby.sl2.i32.language.subtitle.favoured","setPrimarySubtitle"),
 SC(AudioDescriptionMix,Accessibility,"Audio description mix","kilby.sl2.i32.tvservice.audiodescription.fader.mode","setFaderControl"),
 SC(AudioDescriptionVolume,Accessibility,"Audio description volume","kilby.sl2.i32.tvservice.audiodescription.volume","setAudioTypeVolume"),
 SC(HighContrast,Accessibility,"High contrast menus","kilby.sl2.i32.basic.settings.menu.high.contrast","setMenuHighContrast"),
 SC(VoiceGuide,Accessibility,"Voice guide","kilby.sl2.i32.tts.menu.audio","setTtsMenuAudio"),
 SC(VoiceRate,Accessibility,"Voice guide rate","kilby.sl2.i32.tts.rate","setTtsRate"),
 SC(VoicePitch,Accessibility,"Voice guide pitch","kilby.sl2.i32.tts.pitch","setTtsPitch"),
 SC(VoiceVolume,Accessibility,"Voice guide volume","kilby.sl2.i32.tts.volume","setTtsVolume: 0..100"),
 SC(OsdLanguage,System,"Menu language","kilby.sl2.i32.language.osd","setOsd"),
 SC(TimeFormat,System,"Time format","kilby.sl2.i32.datetime.format","setTimeFormat"),
 SC(DateFormat,System,"Date format","kilby.sl2.i32.datetime.date.pattern","setDatePattern"),
 SC(TimeZone,System,"Time zone","kilby.sl2.i32.datetime.timezone.id","setTimeZone"),
 SC(TimeZoneSync,System,"Automatic time zone","kilby.sl2.i32.datetime.timezone.sync.enable","setTimeZoneSyncFlag"),
 SC(DaylightSaving,System,"Daylight saving time","kilby.sl2.i32.datetime.daylight.saving.time","setDaylightSavings"),
 SC(SleepTimer,System,"Sleep timer","kilby.sl2.i32.timerfunctions.hotelmode.sleep.timer","setSleepTimer"),
 SC(AutoSleep,System,"Automatic sleep","kilby.sl2.i32.timerfunctions.auto.sleep","setAutoSleepSwitch"),
 SC(NoSignalAutoStandby,System,"Auto standby (no signal)","kilby.sl2.i32.system.nosignal.autostandby","setAutoStandbyNoSignal"),
 SC(FastPowerOn,System,"Fast power on","kilby.sl2.i32.system.pwr.standby.mode","setFastPowerOn"),
 SC(PowerOnMode,System,"Power on mode","kilby.sl2.i32.hisfactory.power.manager.mode","setPowerOnMode"),
 SC(PowerIndicator,System,"Power indicator light","kilby.sl2.system.power.indicator","setPowerIndicator"),
 SC(MenuTimeout,System,"Menu timeout","kilby.sl2.i32.basic.settings.menu.delay.disappear","setMenuDelayDisappear"),
 SC(ScreenSaverTime,System,"Screen saver timer","kilby.sl2.i32.system.screensaver.time","setScreenSaverTime"),
 SC(AudioOnly,System,"Audio only (screen off)","kilby.sl2.i32.system.audio.only","setAudioOnly"),
 {Contract::ParentalLock,Category::Parental,"Parental lock status",Kind::ReadOnly,"kilby.sl2.i32.parental.lock.switch.mode","getSModel (read-only while PIN unlock unqualified)",-1},
 SC(ParentalAge,Parental,"Age restriction","kilby.sl2.i32.parental.lock.age","setAge"),
 SC(BlockUnrated,Parental,"Block unrated programmes","kilby.sl2.i32.parental.lock.unrated","setBlockUnrated"),
 SC(AgeRelated,Parental,"Age-related restrictions","kilby.sl2.i32.parental.lock.age-related","setAgeRelated: not ATSC"),
 {Contract::NetworkStatus,Category::Network,"Connection status",Kind::ReadOnly,"kilby.sl2.i32.network.enum.link","Pl.NETWORK_ENUM_LINK_*",-1},
 {Contract::NetworkAddress,Category::Network,"IP address",Kind::ReadOnly,"kilby.sl2.str.network.ip-address","getIpAddress",-1},
 {Contract::NetworkScan,Category::Network,"Find wireless networks",Kind::Workflow,"kilby.sl2.i32.network.enum.access-points.search","startWifiSearch / stopSearchWifi",-1},
 {Contract::WiredDhcp,Category::Network,"Ethernet (automatic)",Kind::Workflow,"kilby.sl2.action.network.wired.set","setNetworkType: ETHER=1, ip-config=0",-1},
 {Contract::WiredStatic,Category::Network,"Ethernet (manual IPv4)",Kind::Workflow,"kilby.sl2.action.network.wired.set","5646.js manual ip-config=1; setNetworkIpInfo / setNetworkIpSetType",-1},
 {Contract::WifiConnect,Category::Network,"Wireless setup",Kind::Workflow,"kilby.sl2.action.network.wireless.set","startConnectWifi; Pl security map",-1},
 {Contract::ManualTune,Category::Channels,"Manual tuning",Kind::Workflow,"kilby.sl2.action.channel.search.start","9893.js / 6438.js / 9275.js broadcast manual tune",-1},
 {Contract::AutoTune,Category::Channels,"Automatic tuning",Kind::Workflow,"kilby.sl2.action.channel.search.start","app.js broadcast auto start",-1},
 {Contract::PinConfirm,Category::Parental,"Enter parental PIN",Kind::Workflow,"kilby.sl2.action.parental.lock.pin.request.confirm","stateful PIN unlock [1, entered PIN]; action completion is not an authentication verdict",-1},
 {Contract::ChangePin,Category::Parental,"Change parental PIN",Kind::Workflow,"kilby.sl2.str.parental.lock.pin","4074.js confirmed new PIN; requires scoped vendor authorization",-1},
 {Contract::InputLocks,Category::Inputs,"Input locks",Kind::Workflow,"kilby.sl2.str.parental.lock.inputSource","setInputSourceLock comma-separated source tokens",-1},
 {Contract::InputRename,Category::Inputs,"Rename inputs",Kind::Workflow,"kilby.sl2.action.source.input.rename","all-inputs/js/app.js InputRename [sourceId, rename<=18]",-1},
 {Contract::ChannelEdit,Category::Channels,"Channel list / favourites",Kind::Workflow,"kilby.sl2.action.servicelist.set.service.attribute","6468.js standard-dependent service attribute action",-1},
 {Contract::Bluetooth,Category::Sound,"Bluetooth audio devices",Kind::Workflow,"kilby.sl2.action.bluetooth.search.start","startSearchBTDevice / stopSearchBTDevice",-1},
 {Contract::About,Category::Support,"Device information",Kind::ReadOnly,"","integration supplies non-secret device summary",-1},
 {Contract::SoftwareUpdate,Category::Support,"Software update",Kind::Prohibited,"","OTA prohibited",-1},
 {Contract::WirelessMode,Category::Network,"Enable wireless interface",Kind::Workflow,"kilby.sl2.action.network.wireless.set","setNetworkType: WIRELESS=2, ip-config=0",-1},
 {Contract::BluetoothSelect,Category::Sound,"Select Bluetooth device",Kind::Workflow,"kilby.sl2.action.bluetooth.device.select","changeBTDeviceStatus: pair/connect/disconnect",-1},
 {Contract::BluetoothDelete,Category::Sound,"Forget Bluetooth device",Kind::Workflow,"kilby.sl2.action.bluetooth.device.delete","changeBTDeviceStatus: UNPAIRE=1",-1},
 {Contract::BluetoothEnable,Category::Sound,"Enable Bluetooth",Kind::Workflow,"kilby.sl2.action.bluetooth.enable","setBTStatus ON",-1},
 {Contract::BluetoothDisable,Category::Sound,"Disable Bluetooth",Kind::Workflow,"kilby.sl2.action.bluetooth.disable","setBTStatus OFF",-1},
 {Contract::ChannelAttributeSet,Category::Channels,"Edit channel attribute",Kind::Workflow,"kilby.sl2.action.servicelist.set.service.attribute","6468.js / 121.js / 5071.js",-1},
 {Contract::FactoryReset,Category::Support,"Factory reset / reboot",Kind::Prohibited,"","reset and reboot prohibited",-1}
#undef OLD
#undef SC
 };return d;
}
inline const Descriptor* descriptor(Contract id){for(const auto& d:descriptors())if(d.id==id)return &d;return nullptr;}
inline const char* categoryName(Category c){static const char* names[]={"Picture","Sound","Network","Channels","Parental controls","Inputs and HDMI-CEC","Accessibility","System, time and language","Support","Bluetooth"};unsigned i=unsigned(c);return i<10?names[i]:"Settings";}
struct Choice { int value; std::string label; bool operator==(const Choice& b)const{return value==b.value&&label==b.label;} };
// Integration supplies independently qualified domains, NOT arbitrary key names.
// revision binds all domain/policy/challenge information to submit-time revalidation.
inline bool internalContract(Contract id){return id==Contract::BluetoothSelect||id==Contract::BluetoothDelete||id==Contract::BluetoothEnable||id==Contract::BluetoothDisable||id==Contract::ChannelAttributeSet;}
inline bool pictureSoundScalar(Contract id){const auto* d=descriptor(id);return d&&d->kind==Kind::Scalar&&d->legacy<0&&(d->category==Category::Picture||d->category==Category::Sound);}
inline bool systemCecAccessibilityScalar(Contract id){
 switch(id){
 case Contract::CecControl:case Contract::CecAutoPowerOff:case Contract::CecAutoPowerOn:case Contract::TvAutoPowerOn:
 case Contract::Subtitles:case Contract::SubtitleEnabled:case Contract::SubtitleLanguage:case Contract::AudioDescriptionMix:case Contract::AudioDescriptionVolume:
 case Contract::HighContrast:case Contract::VoiceGuide:case Contract::VoiceRate:case Contract::VoicePitch:case Contract::VoiceVolume:
 case Contract::OsdLanguage:case Contract::TimeFormat:case Contract::DateFormat:case Contract::TimeZone:case Contract::TimeZoneSync:case Contract::DaylightSaving:
 case Contract::SleepTimer:case Contract::AutoSleep:case Contract::NoSignalAutoStandby:case Contract::FastPowerOn:case Contract::PowerOnMode:case Contract::PowerIndicator:
 case Contract::MenuTimeout:case Contract::ScreenSaverTime:case Contract::AudioOnly:
 case Contract::ParentalAge:case Contract::BlockUnrated:case Contract::AgeRelated:
  return true;
 default:return false;
 }
}
inline bool inputLockContract(Contract id){return id==Contract::InputLocks;}
inline bool inputRenameContract(Contract id){return id==Contract::InputRename;}
inline bool channelEditContract(Contract id){return id==Contract::ChannelEdit||id==Contract::ChannelAttributeSet;}
inline bool networkWorkflowContract(Contract id){
 return id==Contract::NetworkScan||id==Contract::WiredDhcp||id==Contract::WiredStatic||id==Contract::WirelessMode||id==Contract::WifiConnect;
}
inline bool bluetoothWorkflowContract(Contract id){
 return id==Contract::Bluetooth||id==Contract::BluetoothEnable||id==Contract::BluetoothDisable||id==Contract::BluetoothSelect||id==Contract::BluetoothDelete;
}
inline bool resetWorkflowContract(Contract id){
 return id==Contract::ResetPicture||id==Contract::ResetSound||id==Contract::ResetEqualizer||
        id==Contract::ResetWhiteBalance2pt||id==Contract::ResetWhiteBalance20pt||
        id==Contract::ResetWhiteBalance10pt||id==Contract::ResetColorTuner;
}
inline bool tuningWorkflowContract(Contract id){return id==Contract::ManualTune||id==Contract::AutoTune;}
inline bool equalizerScalar(Contract id){
 switch(id){
 case Contract::Eq5Band120Hz:case Contract::Eq5Band500Hz:case Contract::Eq5Band1k5Hz:case Contract::Eq5Band5kHz:case Contract::Eq5Band10kHz:
 case Contract::Eq7Band100Hz:case Contract::Eq7Band250Hz:case Contract::Eq7Band600Hz:case Contract::Eq7Band1kHz:case Contract::Eq7Band2k5Hz:case Contract::Eq7Band6kHz:case Contract::Eq7Band10kHz:
  return true;
 default:return false;
 }
}
inline bool whiteBalanceSliderScalar(Contract id){
 switch(id){
 case Contract::Wb2ptROffset:case Contract::Wb2ptGOffset:case Contract::Wb2ptBOffset:
 case Contract::Wb2ptRGain:case Contract::Wb2ptGGain:case Contract::Wb2ptBGain:
 case Contract::Wb20ptRed:case Contract::Wb20ptGreen:case Contract::Wb20ptBlue:
 case Contract::Wb10ptRed:case Contract::Wb10ptGreen:case Contract::Wb10ptBlue:
  return true;
 default:return false;
 }
}
inline bool colorTunerSliderScalar(Contract id){
 return id==Contract::ColorTunerHue||id==Contract::ColorTunerSat||id==Contract::ColorTunerLuma;
}
struct Snapshot {
 bool available=false,qualified=false,unsupported=false; uint64_t revision=0,expires=0;
 int value=0,minimum=0,maximum=0; std::vector<Choice> choices;
 std::string display; // non-secret, bounded UI text only
 int networkMode=0; // NetworkStatus only: 1 Ethernet, 2 Wi-Fi
 std::vector<int> securityModes;
 std::vector<InputSource> inputSources;std::vector<std::string> lockedSources;
 std::vector<BluetoothDevice> bluetoothDevices;std::vector<BroadcastChannel> channels;
 TunerProfile tunerProfile=TunerProfile::Unqualified;std::string country;int tunerSource=0;std::vector<TuningChannel> tuningChannels;
 uint64_t authorization=0,authorizedGeneration=0,authorizedSequence=0;
 uint64_t challengeGeneration=0,challengeSequence=0;std::string pairingCode;
 unsigned pinLength=0; uint64_t challenge=0; // opaque token, never a stored PIN
};
class Secret {
 char bytes_[129]={};size_t size_=0;
public:
 Secret()=default;Secret(const Secret&)=delete;Secret& operator=(const Secret&)=delete;
 ~Secret(){clear();}
 void clear(){volatile char* p=bytes_;for(size_t i=0;i<sizeof bytes_;++i)*p++=0;size_=0;}
 size_t size()const{return size_;}const char* data()const{return bytes_;}
 bool append(char c){if(size_>=128||c<32||c>126)return false;bytes_[size_++]=c;return true;}
 void erase(){if(size_)bytes_[--size_]=0;}
 void assign(const Secret& s){clear();for(size_t i=0;i<s.size();++i)append(s.data()[i]);}
};
struct Network {std::string ssid,bssid,address,mask,gateway,dns1,dns2;int security=0;};
struct AccessPoint {std::string ssid,bssid;int security=0,signal=0;};
enum class Result { Pending, Succeeded, Rejected, Failed, Cancelled };
struct Request {
 Contract id=Contract::Volume; uint64_t generation=0,sequence=0,revision=0,challenge=0;
 uint64_t authorization=0,authorizedGeneration=0,authorizedSequence=0;
 std::string target,text;bool enabled=false;int expectedState=-1;ChannelAttribute attribute=ChannelAttribute::Lock;TunerProfile tunerProfile=TunerProfile::Unqualified;
 int value=0; Network network; const char* secret=nullptr;size_t secretSize=0;
};
struct Completion {
 uint64_t generation=0,sequence=0;Result result=Result::Pending;
 bool settled=false; // terminal result includes confirmed rollback/resource release
 int setterStatus=0; // last numeric setter send status, when a legacy scalar setter ran
 int progress=-1;std::vector<AccessPoint> networks;
};
struct Adapter {
 void* context=nullptr;
 bool (*read)(void*,Contract,Snapshot&)=nullptr;
 // Bounded submission only. Copy/consume borrowed secret before returning; never log it.
 // Must revalidate ownership, hotel/parental/consent/resources, revision, and domain.
 bool (*submit)(void*,const Request&)=nullptr;
 // Nonblocking: one cached completion per call, not a network/RPC wait.
 bool (*poll)(void*,uint64_t,uint64_t,Completion&)=nullptr;
 // True means cancellation acknowledged, rollback/cleanup complete, and no later side effect.
 bool (*cancel)(void*,uint64_t,uint64_t)=nullptr;
 // Local, synchronous, idempotent invalidation of a scoped PIN-change grant.
 void (*revoke)(void*,uint64_t)=nullptr;
 // Answers only a current challenge bound to the existing Bluetooth operation.
 bool (*pairChoice)(void*,uint64_t,uint64_t,uint64_t,bool)=nullptr;
};
inline bool validSnapshot(const Snapshot& s,uint64_t now){return s.available&&s.qualified&&s.revision&&s.expires>now&&s.expires-now<=30000;}
inline bool scalarDomain(Contract id,const Snapshot& s,int value){
 const auto* d=descriptor(id);if(!d||d->kind!=Kind::Scalar||s.minimum>s.maximum||value<s.minimum||value>s.maximum)return false;
 if(d->legacy>=0){const auto& c=controls[d->legacy];if(s.minimum<c.minimum||s.maximum>c.maximum)return false;}
 if(id==Contract::Colour&&(s.minimum<0||s.maximum>100))return false;
 if(id==Contract::Tint&&(s.minimum<-50||s.maximum>50))return false;
 if(id==Contract::DigitalAudioDelay&&(s.minimum<0||s.maximum>25))return false;
 if((id==Contract::AudioDescriptionVolume||id==Contract::VoicePitch||id==Contract::VoiceVolume)&&(s.minimum<0||s.maximum>100))return false;
 if(equalizerScalar(id)&&(s.minimum<-20||s.maximum>20))return false;
 if((whiteBalanceSliderScalar(id)||colorTunerSliderScalar(id))&&(s.minimum<-100||s.maximum>100))return false;
 if(!s.choices.empty()){if(s.choices.size()>256)return false;bool found=false;for(const auto& c:s.choices){if(c.label.empty()||c.label.size()>80||c.value<s.minimum||c.value>s.maximum)return false;if(c.value==value)found=true;}return found;}
 // Only controls with evidenced scalar bounds may be exposed as unlabelled sliders.
 return d->legacy>=0||id==Contract::Colour||id==Contract::Tint||id==Contract::DigitalAudioDelay||id==Contract::AudioDescriptionVolume||id==Contract::VoicePitch||id==Contract::VoiceVolume||equalizerScalar(id)||whiteBalanceSliderScalar(id)||colorTunerSliderScalar(id);
}
inline bool ipv4(const std::string& text,uint32_t* output=nullptr){
 uint32_t value=0;size_t at=0;for(unsigned part=0;part<4;++part){unsigned n=0,digits=0;while(at<text.size()&&text[at]>='0'&&text[at]<='9'){n=n*10+unsigned(text[at++]-'0');if(++digits>3||n>255)return false;}if(!digits)return false;value=(value<<8)|n;if(part<3&&(at>=text.size()||text[at++]!='.'))return false;}if(at!=text.size())return false;if(output)*output=value;return true;
}
inline bool staticNetwork(const Network& n){uint32_t mask=0;if(!ipv4(n.address)||!ipv4(n.mask,&mask)||!ipv4(n.gateway)||!ipv4(n.dns1)||!ipv4(n.dns2)||!mask)return false;uint32_t inverse=~mask;return (inverse&(inverse+1))==0;}
inline bool validateRequest(const Request& r,const Snapshot& s,uint64_t now){
 const auto* d=descriptor(r.id);if(!d||!r.generation||!r.sequence||!validSnapshot(s,now)||r.revision!=s.revision)return false;
 if(d->kind==Kind::Scalar)return scalarDomain(r.id,s,r.value)&&!r.secretSize;
 if(d->kind!=Kind::Workflow)return false;
 if(r.id==Contract::ChangePin)return s.authorization&&r.authorization==s.authorization&&r.authorizedGeneration==s.authorizedGeneration&&r.authorizedSequence==s.authorizedSequence&&s.pinLength>=4&&s.pinLength<=12&&r.secretSize==s.pinLength;
 if(r.id==Contract::WifiConnect){if(s.securityModes.size()>14)return false;bool found=s.securityModes.empty()&&(r.network.security==0||r.network.security==3||r.network.security==6);for(int mode:s.securityModes)if(mode==r.network.security)found=true;if(!found)return false;}
 if(r.id==Contract::PinConfirm)return s.challenge&&r.challenge==s.challenge&&s.pinLength>=4&&s.pinLength<=12&&r.secretSize==s.pinLength;
 return r.id==Contract::WifiConnect||!r.secretSize;
}
// A complete fixed recipe, passed to an integration-owned transaction executor.
// No partial writes may start until the whole recipe and rollback are admitted.
enum class StepType { Integer, String, Action, SecretString, SecretAction, StringThenIntegers, SourceAdmission, AwaitScanStopped, AwaitScanFinished };
struct Step {StepType type;const char* key;int integer;std::vector<std::string> arguments;std::vector<int> integerArguments;
 Step(StepType t,const char* k,int n,std::vector<std::string> a,std::vector<int> i={}):type(t),key(k),integer(n),arguments(a),integerArguments(i){}
};
// This is a recipe builder, not authorization: validateRequest plus fresh integration
// ownership/policy/resource checks are mandatory before executing any returned step.
inline bool extendedRecipe(const Request&,const Snapshot*,std::vector<Step>&);
inline bool recipe(const Request& r,std::vector<Step>& out,const Snapshot* snapshot=nullptr){
 out.clear();const auto* d=descriptor(r.id);if(!d||d->kind==Kind::Prohibited||d->kind==Kind::Unqualified||d->kind==Kind::ReadOnly)return false;
 if(d->kind==Kind::Scalar){if(r.id==Contract::PictureMode)out.push_back({StepType::Action,"kilby.sl2.action.video.set.picture.adjustment",0,{std::to_string(r.value),"1","1"}});else out.push_back({StepType::Integer,d->key,r.value,{}});return true;}
 auto integer=[&](const char* k,int v){out.push_back({StepType::Integer,k,v,{}});};
 auto string=[&](const char* k,const std::string& v){out.push_back({StepType::String,k,0,{v}});};
 if(r.id==Contract::NetworkScan){integer(d->key,1);return true;}
 if(r.id==Contract::WiredDhcp||r.id==Contract::WirelessMode){integer("kilby.sl2.i32.network.enum.networking",r.id==Contract::WiredDhcp?1:2);integer("kilby.sl2.i32.network.enum.ip-config",0);out.push_back({StepType::Action,d->key,0,{}});return true;}
 if(r.id==Contract::WiredStatic){
  if(!staticNetwork(r.network))return false;
  string("kilby.sl2.str.network.ip-address",r.network.address);string("kilby.sl2.str.network.subnet-mask",r.network.mask);string("kilby.sl2.str.network.gateway",r.network.gateway);string("kilby.sl2.str.network.dns-server-1",r.network.dns1);string("kilby.sl2.str.network.dns-server-2",r.network.dns2);integer("kilby.sl2.i32.network.enum.ip-config",1);out.push_back({StepType::Action,d->key,0,{}});return true;
 }
 if(r.id==Contract::WifiConnect){
  // Only the firmware-evidenced personal/WEP variants; enterprise remains excluded.
  if(r.network.ssid.empty()||r.network.ssid.size()>32||r.network.bssid.size()!=17||!supportedWirelessSecurity(r.network.security))return false;
  for(size_t i=0;i<17;++i){char c=r.network.bssid[i];if(i%3==2?c!=':':!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return false;}
  if(r.network.security==0?r.secretSize!=0:(r.network.security==1||r.network.security==4)?(r.secretSize!=5&&r.secretSize!=13):(r.secretSize<8||r.secretSize>63))return false;
  if(r.secretSize&&!r.secret)return false;
  // Network type must already be wireless; switching interfaces is a separate admitted operation.
  integer("kilby.sl2.i32.network.enum.ip-config",0);
  string("kilby.sl2.str.network.ssid",r.network.ssid);integer("kilby.sl2.i32.network.enum.encryption",r.network.security);
  out.push_back({StepType::SecretString,"kilby.sl2.str.network.encryption.passphrase",0,{}});
  string("kilby.sl2.str.network.bssid",r.network.bssid);integer("kilby.sl2.i32.network.enum.eap.method",4);integer("kilby.sl2.i32.network.enum.eap.auth",0);
  string("kilby.sl2.str.network.eap.identity","");out.push_back({StepType::Action,d->key,0,{}});return true;
 }
 if(r.id==Contract::PinConfirm){
  if(!r.challenge||!r.secret||r.secretSize<4||r.secretSize>12)return false;
  for(size_t i=0;i<r.secretSize;++i)if(r.secret[i]<'0'||r.secret[i]>'9')return false;
  // Backend 0xd1d014 independently compares argument 1 for parental requests.
  // Prefix 1 requests that stateful path, NOT a successful verdict. The private
  // secret would follow this prefix; the opaque challenge is never a wire arg.
  // Production transport still refuses PIN until scope/verdict are qualified.
  out.push_back({StepType::SecretAction,d->key,0,{"1"}});return true;
 }
 if(r.id==Contract::ResetPicture){out.push_back({StepType::Action,d->key,0,{"1"}});return true;}
 if(r.id==Contract::ResetSound||r.id==Contract::ResetEqualizer||r.id==Contract::ResetWhiteBalance2pt||
    r.id==Contract::ResetWhiteBalance20pt||r.id==Contract::ResetWhiteBalance10pt||r.id==Contract::ResetColorTuner){
  out.push_back({StepType::Action,d->key,0,{}});return true;
 }
 return extendedRecipe(r,snapshot,out);
}
// Only the scan-stop setter is evidenced. A connection/tuning/PIN cancellation
// must NOT be invented from it. Caller first verifies the owned scan is active.
inline bool scanCancellationRecipe(Contract id,int current,std::vector<Step>& out){
 out.clear();if(id!=Contract::NetworkScan||current!=1)return false;
 out.push_back({StepType::Integer,"kilby.sl2.i32.network.enum.access-points.search",0,{}});return true;
}
}

#include "native_settings_extended_recipes.hpp"
