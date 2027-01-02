#define _POSIX_C_SOURCE 200809L
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdint.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "serial_output.h"
#include "arduino/serial_protocol.h"

#define MAX_LEDS ALV_SERIAL_MAX_LEDS
#define MAX_DIMENSION 4096

typedef struct {
    unsigned x0, y0, x1, y1;
} Region;

static unsigned number(const char *arg, unsigned min, unsigned max) {
    char *end;
    errno = 0;
    unsigned long value = strtoul(arg, &end, 10);
    if (errno || !*arg || *end || value < min || value > max) {
        fprintf(stderr, "invalid number: %s (%u..%u)\n", arg, min, max);
        exit(2);
    }
    return (unsigned)value;
}

/* Start at the top-left, walking clockwise. Each LED samples a strip 10%
 * deep and its proportional segment of the corresponding edge. */
static void build_regions(Region *regions, unsigned w, unsigned h,
                          const unsigned counts[4]) {
    unsigned dx = w / 10 + (w < 10), dy = h / 10 + (h < 10);
    unsigned index = 0;
    for (unsigned side = 0; side < 4; ++side) {
        unsigned extent = side % 2 ? h : w;
        for (unsigned i = 0; i < counts[side]; ++i) {
            unsigned start = i * extent / counts[side];
            unsigned end = (i + 1) * extent / counts[side];
            if (end == start) ++end;
            Region r;
            switch (side) {
                case 0: r = (Region){start, 0, end, dy}; break;
                case 1: r = (Region){w - dx, start, w, end}; break;
                case 2: r = (Region){w - end, h - dy, w - start, h}; break;
                default: r = (Region){0, h - end, dx, h - start}; break;
            }
            regions[index++] = r;
        }
    }
}

static void sample(const unsigned char *pixels, unsigned width,
                   const Region *regions, unsigned count,
                   unsigned char *rgb, int smooth) {
    for (unsigned i = 0; i < count; ++i) {
        Region r = regions[i];
        uint64_t sums[3] = {0, 0, 0};
        unsigned area = (r.x1 - r.x0) * (r.y1 - r.y0);
        for (unsigned y = r.y0; y < r.y1; ++y) {
            const unsigned char *p = pixels + 3 * ((size_t)y * width + r.x0);
            for (unsigned x = r.x0; x < r.x1; ++x, p += 3) {
                sums[0] += p[0];
                sums[1] += p[1];
                sums[2] += p[2];
            }
        }
        for (unsigned c = 0; c < 3; ++c) {
            unsigned value = (unsigned)((sums[c] + area / 2) / area);
            unsigned char *out = &rgb[3 * i + c];
            *out = smooth ? (unsigned char)((*out + value + 1) / 2) : (unsigned char)value;
        }
    }
}

/* A one-second realtime timeout lets WLED return to its preset if the
 * capture source refuses a frame, stops or disconnects. */
static int emit(int fd, const unsigned char *packet, size_t size) {
    if (fd < 0) return fwrite(packet, 1, size, stdout) == size && fflush(stdout) == 0;
    return send(fd, packet, size, 0) == (ssize_t)size;
}

/* DDP (Distributed Display Protocol, 3waylabs). 10-byte header then raw RGB.
 * Port 4048. flags=VER1|PUSH, type=0x0B (RGB 8-bit 3 channels), id=1. */
static void ddp_header(unsigned char *h, unsigned leds, unsigned char seq) {
    unsigned len = leds * 3;
    h[0] = 0x41;              /* version 1 | push */
    h[1] = seq;               /* sequence 1-15, 0 = unused */
    h[2] = 0x0B;              /* RGB 24-bit */
    h[3] = 1;                 /* display id */
    h[4] = 0; h[5] = 0; h[6] = 0; h[7] = 0;  /* offset 0 */
    h[8] = (unsigned char)(len >> 8);
    h[9] = (unsigned char)(len & 0xff);
}

/* Rotate the physical order: the strip's first LED sits `rot` positions into
 * the clockwise top-left walk. Hyperion's input position + reverse direction
 * collapse into a single rotation here. */
static void rotate_leds(unsigned char *rgb, unsigned count, unsigned rot) {
    if (!rot || count < 2) return;
    static unsigned char tmp[3 * MAX_LEDS];
    memcpy(tmp, rgb, 3 * count);
    for (unsigned i = 0; i < count; ++i)
        memcpy(rgb + 3 * i, tmp + 3 * ((i + rot) % count), 3);
}

int main(int argc, char **argv) {
    /* optional flags, removed from argv before positional parsing */
    int test_sides = 0;
    unsigned rot = 0;
    int reverse = 0;
    double gamma = 1.0;
    {
        int kept = 1;
        for (int i = 1; i < argc; ++i) {
            if (strcmp(argv[i], "--offset") == 0 && i + 1 < argc) {
                rot = number(argv[++i], 0, MAX_LEDS);
                continue;
            }
            if (strcmp(argv[i], "--test-sides") == 0) {
                test_sides = 1;
                continue;
            }
            if (strcmp(argv[i], "--reverse") == 0) {
                reverse = 1;
                continue;
            }
            if (strcmp(argv[i], "--gamma") == 0 && i + 1 < argc) {
                gamma = strtod(argv[++i], NULL);
                if (!(gamma > 0.0 && gamma <= 4.0)) {
                    fprintf(stderr, "gamma must be 0..4\n");
                    return 2;
                }
                continue;
            }
            argv[kept++] = argv[i];
        }
        argc = kept;
    }
    if (argc < 8) goto usage;
    unsigned w, h;
    unsigned char *pixels = NULL;
    int raw = strcmp(argv[1], "--raw") == 0;
    int offset;
    if (raw && (argc == 9 || argc == 10)) {
        w = number(argv[2], 1, MAX_DIMENSION);
        h = number(argv[3], 1, MAX_DIMENSION);
        offset = 4;
    } else if (strcmp(argv[1], "--png") == 0 && (argc == 8 || argc == 9)) {
        int iw, ih, channels;
        if (!stbi_info(argv[2], &iw, &ih, &channels) || iw < 1 || ih < 1 ||
            iw > MAX_DIMENSION || ih > MAX_DIMENSION) {
            fprintf(stderr, "invalid or unsupported PNG: %s\n", argv[2]);
            return 1;
        }
        pixels = stbi_load(argv[2], &iw, &ih, &channels, 3);
        if (!pixels) {
            fprintf(stderr, "PNG decode failed: %s\n", stbi_failure_reason());
            return 1;
        }
        w = (unsigned)iw;
        h = (unsigned)ih;
        offset = 3;
    } else goto usage;

    unsigned counts[4], count = 0;
    for (int i = 0; i < 4; ++i) {
        counts[i] = number(argv[offset + i], 0, MAX_LEDS);
        count += counts[i];
    }
    if (!count || count > MAX_LEDS) {
        fprintf(stderr, "total LED count must be 1..%d\n", MAX_LEDS);
        free(pixels);
        return 2;
    }
    const char *destination = argv[offset + 4];
    int serial = strncmp(destination, "serial:", 7) == 0;
    int ddp = strncmp(destination, "ddp://", 6) == 0;
    int fd = -1;
    unsigned char seq = 1;
    if (serial) {
        unsigned baud = argc > offset + 5 ? number(argv[offset + 5], 1, 500000) : 500000;
        fd = serial_output_open(destination + 7, baud);
        if (fd < 0) {
            perror("serial port (115200 or 500000 baud)");
            free(pixels);
            return 1;
        }
    } else if (strcmp(destination, "-") != 0) {
        unsigned port;
        const char *ip;
        if (ddp) {
            port = argc > offset + 5 ? number(argv[offset + 5], 1, 65535) : 4048;
            ip = destination + 6;
        } else {
            port = argc > offset + 5 ? number(argv[offset + 5], 1, 65535) : 21324;
            ip = destination;
        }
        struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
        if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
            fprintf(stderr, "destination must be an IPv4 address, serial:DEVICE, ddp://IP or '-'\n");
            free(pixels);
            return 2;
        }
        fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
            perror("UDP socket");
            if (fd >= 0) close(fd);
            free(pixels);
            return 1;
        }
    }
    size_t bytes = (size_t)w * h * 3;
    if (raw) pixels = malloc(bytes);
    if (!pixels) {
        fprintf(stderr, "out of memory\n");
        if (fd >= 0) close(fd);
        return 1;
    }
    Region regions[MAX_LEDS];
    build_regions(regions, w, h, counts);
    unsigned char packet[10 + 3 * MAX_LEDS];
    if (!ddp) { packet[0] = 2; packet[1] = 1; }
    int result = 0, have_previous = 0;
    do {
        if (raw) {
            size_t got = fread(pixels, 1, bytes, stdin);
            if (!got && feof(stdin)) break;
            if (got != bytes) {
                fprintf(stderr, "incomplete RGB24 frame (%zu/%zu bytes)\n", got, bytes);
                result = 1;
                break;
            }
        }
        if (test_sides) {
            static const unsigned char side_colors[4][3] =
                {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}};
            unsigned idx = 0;
            for (int s = 0; s < 4; ++s)
                for (unsigned i = 0; i < counts[s]; ++i)
                    memcpy(packet + (ddp ? 10 : 2) + 3 * (idx++), side_colors[s], 3);
        } else {
            sample(pixels, w, regions, count, packet + (ddp ? 10 : 2), have_previous);
        }
        if (gamma != 1.0) {
            unsigned char *px = packet + (ddp ? 10 : 2);
            for (unsigned i = 0; i < 3 * count; ++i)
                px[i] = (unsigned char)(255.0 * pow(px[i] / 255.0, 1.0 / gamma) + 0.5);
        }
        rotate_leds(packet + (ddp ? 10 : 2), count, rot);
        if (reverse) {
            unsigned char tmp[3 * MAX_LEDS];
            memcpy(tmp, packet + (ddp ? 10 : 2), 3 * count);
            for (unsigned i = 0; i < count; ++i)
                memcpy(packet + (ddp ? 10 : 2) + 3 * i, tmp + 3 * ((count - 1) - i), 3);
        }
        if (ddp) ddp_header(packet, count, seq++);
        int sent = serial ? serial_output_frame(fd, packet + 2, count)
                          : emit(fd, packet, ddp ? (size_t)(10 + 3 * count) : (size_t)(2 + 3 * count));
        if (!sent) {
            perror("send frame");
            result = 1;
            break;
        }
        have_previous = 1;
    } while (raw);
    free(pixels);
    if (fd >= 0) close(fd);
    return result;
usage:
    fprintf(stderr, "usage: %s --raw WIDTH HEIGHT TOP RIGHT BOTTOM LEFT DEST [PORT|BAUD]\n"
                    "       %s --png FILE TOP RIGHT BOTTOM LEFT DEST [PORT|BAUD]\n"
                    "DEST: IPv4:21324 (WLED DRGB), ddp://IP:4048 (DDP/ESPHome), serial:/dev/ttyUSB0, or '-'\n"
                    "flags: --offset N, --reverse, --test-sides\n", argv[0], argv[0]);
    return 2;
}
