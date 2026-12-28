#pragma once

#include <array>
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <linux/joystick.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace alvidaa { namespace supervisor {

// The supervisor reads only joystick character devices. The renderer receives
// navigation keys through its existing private service pipe.
class GamepadNavigation {
    struct Pad {
        int fd = -1;
        std::array<uint8_t, ABS_CNT> axes{};
        std::array<uint16_t, KEY_MAX - BTN_MISC + 1> buttons{};
        std::array<int, ABS_CNT> values{};
        std::array<bool, KEY_MAX - BTN_MISC + 1> pressed{};
        unsigned char axis_count = 0, button_count = 0;
        bool armed = false;
        int previous = 0;
        uint64_t repeat_at = 0;

        void close_device() {
            if (fd >= 0) close(fd);
            *this = Pad();
        }
        bool button(unsigned code) const {
            return code >= BTN_MISC && code <= KEY_MAX && pressed[code - BTN_MISC];
        }
        int direction() const {
            int x = values[ABS_HAT0X], y = values[ABS_HAT0Y];
            if (button(BTN_DPAD_LEFT)) x = -32767;
            if (button(BTN_DPAD_RIGHT)) x = 32767;
            if (button(BTN_DPAD_UP)) y = -32767;
            if (button(BTN_DPAD_DOWN)) y = 32767;
            if (!x && !y) { x = values[ABS_X]; y = values[ABS_Y]; }
            const int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
            if (ax < 16000 && ay < 16000) return 0;
            return ax > ay ? (x < 0 ? 3 : 4) : (y < 0 ? 1 : 2);
        }
    };
    std::array<Pad, 6> pads_{};
    uint64_t scan_at_ = 0;

public:
    ~GamepadNavigation() { for (auto& pad : pads_) pad.close_device(); }

    template<class Send, class Log>
    void tick(uint64_t now, bool owned, Send send, Log log) {
        const bool scan = now >= scan_at_;
        if (scan) scan_at_ = now + 1000;
        for (size_t i = 0; i < pads_.size(); ++i) {
            Pad& pad = pads_[i];
            if (pad.fd < 0 && scan) {
                const std::string path = "/dev/input/js" + std::to_string(i);
                pad.fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
                if (pad.fd < 0) continue;
                struct stat st{};
                if (fstat(pad.fd, &st) || !S_ISCHR(st.st_mode) ||
                    major(st.st_rdev) != 13 || minor(st.st_rdev) != i ||
                    ioctl(pad.fd, JSIOCGAXES, &pad.axis_count) < 0 ||
                    ioctl(pad.fd, JSIOCGBUTTONS, &pad.button_count) < 0 ||
                    ioctl(pad.fd, JSIOCGAXMAP, pad.axes.data()) < 0 ||
                    ioctl(pad.fd, JSIOCGBTNMAP, pad.buttons.data()) < 0 ||
                    pad.axis_count > pad.axes.size() || pad.button_count > pad.buttons.size()) {
                    pad.close_device();
                    continue;
                }
                log(path);
            }
            if (pad.fd < 0) continue;
            if (!owned) pad.armed = false;
            auto navigate = [&]() {
                const int direction = pad.direction();
                if (owned && pad.armed && direction && (direction != pad.previous || now >= pad.repeat_at)) {
                    static const char* keys[] = {"", "up", "down", "left", "right"};
                    send(keys[direction]);
                    pad.repeat_at = now + (direction == pad.previous ? 300 : 500);
                }
                pad.previous = direction;
            };
            bool drained = false;
            for (unsigned n = 0; n < 512; ++n) {
                js_event event{};
                const ssize_t count = read(pad.fd, &event, sizeof(event));
                if (count < 0 && errno == EINTR) continue;
                if (count < 0 && errno == EAGAIN) { drained = true; break; }
                if (count != sizeof(event)) { pad.close_device(); break; }
                const unsigned type = event.type & ~JS_EVENT_INIT;
                if (type == JS_EVENT_AXIS && event.number < pad.axis_count) {
                    const unsigned code = pad.axes[event.number];
                    if (code < pad.values.size()) pad.values[code] = event.value;
                }
                if (type == JS_EVENT_BUTTON && event.number < pad.button_count) {
                    const unsigned code = pad.buttons[event.number];
                    if (code < BTN_MISC || code > KEY_MAX) continue;
                    bool& down = pad.pressed[code - BTN_MISC];
                    if (owned && pad.armed && !(event.type & JS_EVENT_INIT) && event.value && !down) {
                        if (code == BTN_SOUTH) send("select");
                        if (code == BTN_EAST) send("back");
                        if (code == BTN_START) send("home");
                    }
                    down = event.value != 0;
                }
                if (!(event.type & JS_EVENT_INIT)) navigate();
            }
            if (pad.fd < 0) continue;
            const int direction = pad.direction();
            if (!pad.armed && drained && owned && !direction && !pad.button(BTN_SOUTH) && !pad.button(BTN_EAST) && !pad.button(BTN_START))
                pad.armed = true;
            navigate();
        }
    }
};

}} // namespace alvidaa::supervisor
