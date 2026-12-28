#pragma once

#include "../native_settings_extended_types.hpp"
#include <cstdio>
#include <istream>
#include <set>
#include <string>
#include <vector>

namespace alvidaa {

// Linux and the vendor settings service may use different punctuation and
// case for the same hardware address.
inline std::string bluetoothAddress(const std::string& value) {
    std::string canonical;
    for (char c : value) {
        if (c == ':' || c == '-' || c == ' ' || c == '\r' || c == '\t') continue;
        if (c >= 'A' && c <= 'F') c += 'a' - 'A';
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return {};
        canonical.push_back(c);
    }
    return canonical.size() == 12 && canonical != "000000000000" ? canonical : std::string();
}

inline int connectedBluetoothDevices(std::istream& input, bool supported,
    const std::vector<native_settings::BluetoothDevice>& devices) {
    std::set<std::string> connected, remotes;
    std::string line;
    bool bluetooth = false, remote = false;
    bool bluetoothSeen = false;
    while (std::getline(input, line)) {
        if (line.compare(0, 7, "I: Bus=") == 0) {
            unsigned bus = 0, vendor = 0, product = 0;
            const int fields = std::sscanf(line.c_str(), "I: Bus=%x Vendor=%x Product=%x",
                                           &bus, &vendor, &product);
            bluetooth = fields >= 1 && bus == 0x0005;
            // The Hisense VIDAA remote advertises this HID vendor/product.
            // Other input devices, including controllers, remain eligible.
            remote = bluetooth && fields == 3 && vendor == 0x000d && product == 0x3838;
            bluetoothSeen = bluetoothSeen || bluetooth;
        }
        if (bluetooth && line.compare(0, 8, "U: Uniq=") == 0) {
            const std::string address = bluetoothAddress(line.substr(8));
            if (!address.empty()) (remote ? remotes : connected).insert(address);
        }
    }
    // Only the audio-profile state is qualified by the VIDAA settings
    // contract. HID devices use the kernel's live inventory above.
    if (supported) for (const auto& device : devices) {
        if (device.state != 2 || (device.profile != 4 && device.profile != 5)) continue;
        const std::string address = bluetoothAddress(device.address);
        if (!address.empty()) connected.insert(address);
    }
    for (const auto& address : remotes) connected.erase(address);
    return supported || bluetoothSeen || !connected.empty() ? int(connected.size()) : -1;
}

} // namespace alvidaa
