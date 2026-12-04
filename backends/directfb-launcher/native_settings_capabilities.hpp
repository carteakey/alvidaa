// SPDX-License-Identifier: MIT
#pragma once
#include "native_settings_contracts.hpp"
#include <vector>

namespace native_settings {

// Declarative VIDAA runtime capability & enum choice catalog.
// Shared across models/generations: per-TV availability and valid options are
// determined dynamically at runtime from live kilby.sl2.* key existence,
// capability flags, feature vectors, and reported [min, max] bounds.
struct CapabilityGate {
    const char* key;
    int minValue;
    bool defaultIfAbsent;
    bool hideWhenOne;
};

struct ChoiceRule {
    int value;
    const char* label;
    const char* gateKey;
    bool defaultIfAbsent;
    bool hideWhenOne;
};

inline const CapabilityGate* contractCapabilityGate(Contract id) {
    static const CapabilityGate kLocalDimming{"kilby.sl2.i32.video.local.dimming.supported", 1, false, false};
    static const CapabilityGate kLowBlueLight{"kilby.sl2.i32.video.low.blue.light.flag", 1, false, false};
    static const CapabilityGate kInstantGameResponse{"kilby.sl2.i32.video.instant.game.response.supported", 1, false, false};
    static const CapabilityGate kOverscan{"kilby.sl2.i32.video.overscan.supported", 1, true, false};
    static const CapabilityGate kColourSpace{"kilby.sl2.i32.video.color.space.supported", 1, true, false};
    static const CapabilityGate kGamma{"kilby.sl2.i32.video.gamma.supported", 1, true, false};
    static const CapabilityGate kHdmiDynamicRange{"kilby.sl2.i32.video.hdmidynamic.range.supported", 1, true, false};
    static const CapabilityGate kUltraSmoothMotion{"kilby.sl2.i32.video.smooth.motion.supported", 1, true, false};
    static const CapabilityGate kClearMotion{"kilby.sl2.i32.video.motion.clearness.supported", 1, false, false};
    static const CapabilityGate kHeadphone{"kilby.sl2.i32.sound.headphone.supported", 1, true, false};
    static const CapabilityGate kWallMount{"kilby.sl2.i32.sound.wallmount.supported", 1, true, false};
    static const CapabilityGate kHdmiEarc{"kilby.sl2.i32.cec.earc.support", 1, true, false};
    static const CapabilityGate kDtsAudio{"kilby.sl2.i32.sound.dts.cert.ver", 1, true, false};
    static const CapabilityGate kTtsSupport{"kilby.sl2.i32.app.setting.tts.support", 1, true, false};
    static const CapabilityGate kNotAtsc{"kilby.sl2.i32.system.current.dtv.standard", 0, true, true};
    switch (id) {
    case Contract::LocalDimming: return &kLocalDimming;
    case Contract::LowBlueLight: return &kLowBlueLight;
    case Contract::InstantGameResponse: return &kInstantGameResponse;
    case Contract::Overscan: return &kOverscan;
    case Contract::ColourSpace: return &kColourSpace;
    case Contract::Gamma: return &kGamma;
    case Contract::HdmiDynamicRange: return &kHdmiDynamicRange;
    case Contract::UltraSmoothMotion: return &kUltraSmoothMotion;
    case Contract::ClearMotion: return &kClearMotion;
    case Contract::HeadphoneVolume: return &kHeadphone;
    case Contract::WallMountSound: return &kWallMount;
    case Contract::HdmiEarc: return &kHdmiEarc;
    case Contract::SurroundSound:
    case Contract::DialogClarity:
    case Contract::BassBoost:
    case Contract::TruVolume:
        return &kDtsAudio;
    case Contract::VoiceGuide:
    case Contract::VoiceRate:
    case Contract::VoicePitch:
    case Contract::VoiceVolume:
        return &kTtsSupport;
    case Contract::AgeRelated:
        return &kNotAtsc;
    default:
        return nullptr;
    }
}

// Returns required networking capability mode (1 = Ethernet, 2 = Wi-Fi, 0 = none).
inline int contractNetworkModeRequirement(Contract id) {
    switch (id) {
    case Contract::WiredDhcp:
    case Contract::WiredStatic:
        return 1;
    case Contract::NetworkScan:
    case Contract::WirelessMode:
    case Contract::WifiConnect:
        return 2;
    default:
        return 0;
    }
}

inline bool contractRequiresBluetooth(Contract id) {
    return id == Contract::Bluetooth || id == Contract::BluetoothEnable ||
           id == Contract::BluetoothDisable || id == Contract::BluetoothSelect ||
           id == Contract::BluetoothDelete;
}

inline std::vector<ChoiceRule> pictureModeChoiceRules(int hdr, bool dolbyIq) {
    if (hdr == 0) {
        return {
            {1, "Standard", nullptr, true, false},
            {0, "Dynamic", nullptr, true, false},
            {3, "Cinema Day", nullptr, true, false},
            {2, "Cinema Night", nullptr, true, false},
            {9, "Filmmaker", "kilby.sl2.i32.video.filmmaker.mode.supported", true, false},
            {5, "Sports", nullptr, true, false},
            {4, "Game", nullptr, true, false},
            {10, "PC", "kilby.sl2.i32.video.pc.mode.support.flag", true, false},
        };
    }
    if (hdr == 1) {
        return {
            {1, "HDR Standard", nullptr, true, false},
            {0, "HDR Dynamic", nullptr, true, false},
            {3, "HDR Day", nullptr, true, false},
            {2, "HDR Night", nullptr, true, false},
            {9, "Filmmaker", "kilby.sl2.i32.video.filmmaker.mode.supported", true, false},
            {5, "HDR Sports", nullptr, true, false},
            {4, "HDR Game", nullptr, true, false},
            {11, "IMAX Cinema", "kilby.sl2.i32.video.imax.mode.support.flag", true, false},
        };
    }
    if (hdr == 2) {
        return {
            {3, dolbyIq ? "Dolby Vision IQ" : "Dolby Vision Bright", nullptr, true, false},
            {2, "Dolby Vision Dark", "kilby.sl2.i32.video.dolby.dark.ui.hide.flag", true, true},
            {1, "Dolby Vision Custom", nullptr, true, false},
            {9, "Filmmaker", "kilby.sl2.i32.video.filmmaker.mode.supported", true, false},
            {4, "Dolby Vision Game", nullptr, true, false},
        };
    }
    if (hdr == 3) {
        return {
            {1, "HDR10+ Standard", nullptr, true, false},
            {0, "HDR10+ Dynamic", nullptr, true, false},
            {3, "HDR10+ Cinema", nullptr, true, false},
            {9, "Filmmaker", "kilby.sl2.i32.video.filmmaker.mode.supported", true, false},
            {4, "HDR10+ Game", nullptr, true, false},
        };
    }
    return {};
}

inline std::vector<ChoiceRule> scalarChoiceRules(Contract id, int variantFlag = 0) {
    switch (id) {
    case Contract::AudioOutput:
        return {
            {1, "TV Speaker", nullptr, true, false},
            {2, "ARC / eARC", nullptr, true, false},
            {3, "Optical (SPDIF)", nullptr, true, false},
            {4, "Bluetooth Speaker", nullptr, true, false},
            {5, "WiSA Speaker", nullptr, true, false},
            {6, "TV + Soundbar Sync", nullptr, true, false},
            {7, "Optical + TV Speaker", nullptr, true, false},
        };
    case Contract::SoundMode:
        return {{0,"Standard",nullptr,true,false},{1,"Speech",nullptr,true,false},{2,"Late Night",nullptr,true,false},{3,"Music",nullptr,true,false},{4,"Theatre",nullptr,true,false},{5,"Sports",nullptr,true,false}};
    case Contract::ColourTemperature:
        return {{0,"Cool",nullptr,true,false},{1,"Standard",nullptr,true,false},{2,"Warm1",nullptr,true,false},{3,"Warm2",nullptr,true,false}};
    case Contract::AspectRatio:
        return {{13,"Auto",nullptr,true,false},{0,"16:9",nullptr,true,false},{1,"4:3",nullptr,true,false},{12,"Movie Zoom",nullptr,true,false},{3,"Dot to Dot",nullptr,true,false},{15,"21:9",nullptr,true,false}};
    case Contract::AdaptiveContrast:
    case Contract::NoiseReduction:
    case Contract::DigitalNoiseReduction:
    case Contract::LocalDimming:
    case Contract::InstantGameResponse:
        return {{0,"Off",nullptr,true,false},{1,"Low",nullptr,true,false},{2,"Medium",nullptr,true,false},{3,"High",nullptr,true,false}};
    case Contract::ColourSpace:
        return {{0,"Auto",nullptr,true,false},{1,"Native",nullptr,true,false},{2,"BT.709",nullptr,true,false},{3,"DCI-P3",nullptr,true,false},{4,"BT.2020",nullptr,true,false},{5,"Adobe RGB",nullptr,true,false}};
    case Contract::Gamma:
        if (variantFlag == 1) {
            return {{0,"2.0",nullptr,true,false},{1,"2.2",nullptr,true,false},{2,"2.4",nullptr,true,false},{3,"BT.1886",nullptr,true,false}};
        }
        return {{4,"1.8",nullptr,true,false},{5,"1.9",nullptr,true,false},{0,"2.0",nullptr,true,false},{6,"2.1",nullptr,true,false},{1,"2.2",nullptr,true,false},{7,"2.3",nullptr,true,false},{2,"2.4",nullptr,true,false},{8,"2.5",nullptr,true,false},{9,"2.6",nullptr,true,false},{3,"BT.1886",nullptr,true,false}};
    case Contract::HdmiFormat:
        return {{0,"Standard",nullptr,true,false},{1,"Enhanced",nullptr,true,false},{2,"Auto",nullptr,true,false},{3,"Enhanced (144Hz/240Hz)",nullptr,true,false}};
    case Contract::HdmiDynamicRange:
        return {{0,"Auto",nullptr,true,false},{1,"Limited",nullptr,true,false},{2,"Full",nullptr,true,false}};
    case Contract::UltraSmoothMotion:
        return {{0,"Off",nullptr,true,false},{5,"Smooth",nullptr,true,false},{4,"Standard",nullptr,true,false},{3,"Clear",nullptr,true,false},{2,"Film",nullptr,true,false},{1,"Custom",nullptr,true,false}};
    case Contract::LowBlueLight:
        if (variantFlag == 1) {
            return {{0,"Off",nullptr,true,false},{1,"On",nullptr,true,false},{2,"Auto",nullptr,true,false}};
        }
        return {{0,"Off",nullptr,true,false},{1,"Low",nullptr,true,false},{2,"Medium",nullptr,true,false},{3,"High",nullptr,true,false},{4,"Very High",nullptr,true,false}};
    case Contract::ClearMotion:
    case Contract::Overscan:
    case Contract::GameMode:
    case Contract::DolbyAtmos:
    case Contract::WallMountSound:
    case Contract::SurroundSound:
    case Contract::DialogClarity:
    case Contract::BassBoost:
    case Contract::TruVolume:
    case Contract::HdmiEarc:
    case Contract::CecControl:
    case Contract::CecAutoPowerOff:
    case Contract::CecAutoPowerOn:
    case Contract::TvAutoPowerOn:
    case Contract::SubtitleEnabled:
    case Contract::HighContrast:
    case Contract::VoiceGuide:
    case Contract::TimeZoneSync:
    case Contract::FastPowerOn:
    case Contract::AudioOnly:
    case Contract::BlockUnrated:
        return {{0,"Off",nullptr,true,false},{1,"On",nullptr,true,false}};
    case Contract::DigitalAudioOut:
        return {
            {3, "Auto", nullptr, true, false},
            {1, "Pass Through", nullptr, true, false},
            {2, "PCM", nullptr, true, false},
            {4, "Dolby Digital", nullptr, true, false},
            {5, "Dolby Digital Plus", nullptr, true, false},
            {6, "DTS Surround", "kilby.sl2.i32.sound.dts.cert.ver", true, false},
        };
    case Contract::Subtitles:
        return {{0,"Off",nullptr,true,false},{1,"Subtitle",nullptr,true,false},{2,"Hard of Hearing",nullptr,true,false}};
    case Contract::AudioDescriptionMix:
        return {{0,"Main Max",nullptr,true,false},{1,"Main louder",nullptr,true,false},{2,"Equal",nullptr,true,false},{3,"Voiceover louder",nullptr,true,false},{4,"Voiceover Max",nullptr,true,false}};
    case Contract::VoiceRate:
        return {{0,"Very Slow",nullptr,true,false},{1,"Slow",nullptr,true,false},{2,"Normal",nullptr,true,false},{3,"Fast",nullptr,true,false},{4,"Very Fast",nullptr,true,false}};
    case Contract::TimeFormat:
        return {{0,"12-hour",nullptr,true,false},{1,"24-hour",nullptr,true,false}};
    case Contract::DateFormat:
        return {{0,"MM/dd/yyyy",nullptr,true,false},{1,"dd/MM/yyyy",nullptr,true,false},{2,"yyyy/MM/dd",nullptr,true,false}};
    case Contract::DaylightSaving:
        return {{0,"Off",nullptr,true,false},{1,"On",nullptr,true,false},{2,"Sync with DTV",nullptr,true,false}};
    case Contract::SleepTimer:
        return {{0,"Off",nullptr,true,false},{10,"10 min",nullptr,true,false},{15,"15 min",nullptr,true,false},{20,"20 min",nullptr,true,false},{30,"30 min",nullptr,true,false},{40,"40 min",nullptr,true,false},{50,"50 min",nullptr,true,false},{60,"60 min",nullptr,true,false},{90,"90 min",nullptr,true,false},{120,"120 min",nullptr,true,false}};
    case Contract::AutoSleep:
        return {{0,"Off",nullptr,true,false},{1,"3 hours",nullptr,true,false},{2,"4 hours",nullptr,true,false}};
    case Contract::NoSignalAutoStandby:
        return {{0,"Off",nullptr,true,false},{1,"15 min",nullptr,true,false}};
    case Contract::PowerOnMode:
        return {{0,"Power on",nullptr,true,false},{1,"Standby",nullptr,true,false},{2,"Remember",nullptr,true,false}};
    case Contract::PowerIndicator:
        return {{0,"Off",nullptr,true,false},{1,"Power",nullptr,true,false},{2,"Always",nullptr,true,false}};
    case Contract::MenuTimeout:
        return {{0,"Off",nullptr,true,false},{10,"10s",nullptr,true,false},{20,"20s",nullptr,true,false},{30,"30s",nullptr,true,false},{60,"60s",nullptr,true,false},{90,"90s",nullptr,true,false},{120,"120s",nullptr,true,false}};
    case Contract::ScreenSaverTime:
        return {{0,"Off",nullptr,true,false},{1,"5 min",nullptr,true,false},{2,"10 min",nullptr,true,false},{3,"20 min",nullptr,true,false}};
    case Contract::AgeRelated:
        return {{0,"Off",nullptr,true,false},{1,"On",nullptr,true,false},{2,"Auto",nullptr,true,false}};
    default:
        return {};
    }
}

// VIDAA SDK language table (sdk.js `dr`), filtered at runtime by each model's [min, max].
inline std::vector<Choice> languageChoices(int minimum, int maximum, int currentValue) {
    struct Entry { int code; const char* name; };
    static const Entry kLanguages[] = {
        {-4,"Multiple languages"},{-3,"Original"},{-2,"Undefined"},
        {0,"German"},{1,"English"},{2,"French"},{3,"Italian"},{4,"Spanish"},{5,"Dutch"},
        {6,"Czech"},{7,"Greek"},{8,"Polish"},{9,"Hungarian"},{10,"Finnish"},{11,"Slovenian"},
        {12,"Slovak"},{13,"Turkish"},{14,"Swedish"},{15,"Danish"},{16,"Portuguese"},{17,"Russian"},
        {18,"Norwegian"},{19,"Simplified Chinese"},{20,"Latvian"},{21,"Lithuanian"},{22,"Estonian"},
        {23,"Ukrainian"},{24,"Romanian"},{25,"Belarusian"},{26,"Serbian"},{27,"Croatian"},
        {28,"Japanese"},{29,"Irish"},{30,"Welsh"},{32,"Gaelic"},{39,"Bulgarian"},{40,"Arabic"},
        {43,"Vietnamese"},{44,"Thai"},{45,"Burmese"},{46,"Uzbekistan"},{47,"Hindi"},{48,"Malaysian"},
        {49,"Hebrew"},{50,"Persian"},{51,"Indonesian"},{52,"Macedonian"},{53,"Albanian"},
        {54,"Kurdish"},{55,"Traditional Chinese"},{56,"Armenian"},{57,"Georgian"},{58,"Urdu"},
        {59,"Amharic"},{61,"Kazakh"},{62,"Azerbaijani"},{63,"Icelandic"},{64,"Bosnian"},
        {66,"Bengal"},{67,"Mongolian"},{68,"Montenegro"},{69,"Tamil"},{70,"Marathi"},{71,"Telugu"},
        {72,"Gujarati"},{73,"Kannada"},{74,"Cambodian"},{75,"Sinhala"},{76,"Malayalam"},{77,"Korean"},
    };
    std::vector<Choice> out;
    bool hasCurrent = false;
    for (const auto& e : kLanguages) {
        if (e.code < minimum || e.code > maximum) continue;
        Choice c; c.value = e.code; c.label = e.name;
        out.push_back(c);
        if (e.code == currentValue) hasCurrent = true;
    }
    if (!hasCurrent && currentValue >= minimum && currentValue <= maximum) {
        Choice c; c.value = currentValue; c.label = "Language " + std::to_string(currentValue);
        out.push_back(c);
    }
    return out;
}

inline std::string formatUtcOffset(int seconds) {
    if (seconds == 65535) return "Auto";
    const bool neg = seconds < 0;
    const int absSec = neg ? -seconds : seconds;
    const int hours = absSec / 3600;
    const int mins = (absSec % 3600) / 60;
    const int rem = absSec % 60;
    std::string out = "UTC";
    out += neg ? '-' : '+';
    out += std::to_string(hours);
    out += ':';
    if (mins < 10) out += '0';
    out += std::to_string(mins);
    if (rem) {
        out += " (";
        out += std::to_string(rem);
        out += "s)";
    }
    return out;
}

inline std::vector<Choice> timeZoneChoices(int minimum, int maximum, int currentValue) {
    std::vector<int> offsets;
    for (int sec = -43200; sec <= 50400; sec += 1800) {
        offsets.push_back(sec);
        if (sec == 19800) offsets.push_back(20700); // UTC+5:45
        if (sec == 30600) offsets.push_back(31500); // UTC+8:45
        if (sec == 45000) offsets.push_back(45900); // UTC+12:45
    }
    offsets.push_back(65535); // Auto
    std::vector<Choice> out;
    bool hasCurrent = false;
    for (int sec : offsets) {
        if (sec < minimum || sec > maximum) continue;
        Choice c; c.value = sec; c.label = formatUtcOffset(sec);
        out.push_back(c);
        if (sec == currentValue) hasCurrent = true;
    }
    if (!hasCurrent && currentValue >= minimum && currentValue <= maximum) {
        Choice c; c.value = currentValue; c.label = formatUtcOffset(currentValue);
        out.push_back(c);
    }
    return out;
}

inline std::vector<Choice> parentalAgeChoices(int dtvStandard, int minimum, int maximum, int currentValue) {
    std::vector<Choice> out;
    auto add = [&](int val, const std::string& label) {
        if (val < minimum || val > maximum) return;
        Choice c; c.value = val; c.label = label;
        out.push_back(c);
    };
    if (dtvStandard == 2) {
        add(1, "None");
        add(2, "Below 10");
        add(3, "Below 12");
        add(4, "Below 14");
        add(5, "Below 16");
        add(6, "Below 18");
    } else {
        add(0, "View all");
        for (int age = 3; age <= 18; ++age) add(age, std::to_string(age) + " years");
        add(20, "Lock all");
    }
    bool hasCurrent = false;
    for (const auto& c : out) if (c.value == currentValue) { hasCurrent = true; break; }
    if (!hasCurrent && currentValue >= minimum && currentValue <= maximum) {
        Choice c; c.value = currentValue;
        c.label = currentValue <= 1 ? "None" : (std::to_string(currentValue) + " years");
        out.push_back(c);
    }
    return out;
}

}
