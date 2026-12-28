"""Regression test for the TV's positive joystick-map ioctl return values."""
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent

HARNESS = r'''
#include "supervisor/gamepad.hpp"
#include <cassert>
#include <cstdarg>
#include <cstring>
#include <deque>
#include <vector>

static std::deque<js_event> events;
static bool connected = true;
extern "C" int __wrap_open(const char* path, int, ...) {
    if (connected && !strcmp(path, "/dev/input/js0")) return 42;
    errno = ENODEV; return -1;
}
extern "C" int __wrap_fstat(int fd, struct stat* st) {
    assert(fd == 42); *st = {}; st->st_mode = S_IFCHR; st->st_rdev = makedev(13,0); return 0;
}
extern "C" int __wrap_ioctl(int, unsigned long request, ...) {
    va_list args; va_start(args,request); void* ptr=va_arg(args,void*); va_end(args);
    switch(request) {
    case JSIOCGAXES: *static_cast<unsigned char*>(ptr)=4; return 0;
    case JSIOCGBUTTONS: *static_cast<unsigned char*>(ptr)=3; return 0;
    case JSIOCGAXMAP: {
        auto* map=static_cast<uint8_t*>(ptr);
        map[0]=ABS_X;map[1]=ABS_Y;map[2]=ABS_HAT0X;map[3]=ABS_HAT0Y;
        return ABS_CNT;
    }
    case JSIOCGBTNMAP: {
        auto* map=static_cast<uint16_t*>(ptr);
        map[0]=BTN_SOUTH;map[1]=BTN_EAST;map[2]=BTN_START;
        return (KEY_MAX-BTN_MISC+1)*sizeof(uint16_t);
    }
    default: assert(false); return -1;
    }
}
extern "C" ssize_t __wrap_read(int, void* data, size_t size) {
    assert(size==sizeof(js_event));
    if(!connected){errno=ENODEV;return -1;}
    if(events.empty()){errno=EAGAIN;return -1;}
    memcpy(data,&events.front(),size);events.pop_front();return size;
}
extern "C" int __wrap_close(int fd) { assert(fd==42);return 0; }

int main() {
    alvidaa::supervisor::GamepadNavigation pad;
    std::vector<std::string> keys; int opens=0;
    auto tick=[&](uint64_t time,bool active){
        pad.tick(time,active,[&](const char* key){keys.emplace_back(key);},[&](const std::string&){++opens;});
    };
    tick(0,true); assert(opens==1);
    // A quick D-pad tap drained in a single supervisor tick is still delivered.
    events.push_back({0,-32767,JS_EVENT_AXIS,3});
    events.push_back({0,0,JS_EVENT_AXIS,3});
    tick(100,true);assert(keys==std::vector<std::string>{"up"});
    events.push_back({0,32767,JS_EVENT_AXIS,0});
    tick(200,true);tick(500,true);tick(700,true);
    assert((keys==std::vector<std::string>{"up","right","right"}));
    events.push_back({0,0,JS_EVENT_AXIS,0});
    events.push_back({0,1,JS_EVENT_BUTTON,0});
    tick(800,true);tick(900,true);
    assert(keys.back()=="select"&&keys.size()==4);
    // During app ownership input is drained and a held button cannot select.
    tick(1000,false);tick(1100,true);assert(keys.size()==4);
    events.push_back({0,0,JS_EVENT_BUTTON,0});
    tick(1200,true);
    events.push_back({0,1,JS_EVENT_BUTTON,1});
    tick(1300,true);assert(keys.back()=="back"&&keys.size()==5);
    events.push_back({0,1,JS_EVENT_BUTTON,2});
    tick(1400,true);assert(keys.back()=="home"&&keys.size()==6);
    connected=false;tick(1500,true);
    connected=true;tick(2000,true);assert(opens==2);
}
'''


class GamepadNavigationTests(unittest.TestCase):
    def test_device_mapping_and_owned_buttons(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "gamepad.cpp"
            binary = Path(directory) / "gamepad"
            source.write_text(HARNESS)
            subprocess.run(
                ["c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HERE), str(source), "-o", str(binary),
                 *[f"-Wl,--wrap={name}" for name in ("open", "fstat", "ioctl", "read", "close")]],
                check=True,
            )
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
