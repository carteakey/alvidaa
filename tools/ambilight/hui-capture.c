/* Portable vendor capture: probe and stream RGB24 from the TV's display
 * pipeline. Successor to hui-capabilities.c (M7332-specific): keeps its
 * argv surface (--available --attach-display --one-frame --stream FRAMES)
 * and adds portability so the same binary works on other MTK boards.
 *
 * Portability rules:
 *  - libHui.so is searched in LD_LIBRARY_PATH dirs then common vendor paths.
 *  - libmi (display attach) is optional: tried, and skipped when absent.
 *  - capture type is probed (--auto) or fixed (--type N), default 16 VIDEO_OSD.
 *  - frame size configurable --size WxH (default 160x90).
 *  - BGRA->RGB assumed; --bgr swaps R/B when the vendor lane is BGR.
 *  - exit 3 = one capture failed after a good run; restart in a fresh process.
 */
#define _POSIX_C_SOURCE 200809L
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <inttypes.h>
#include <sys/stat.h>

static volatile sig_atomic_t stopping;

static void stop_capture(int signal_number) {
    (void)signal_number;
    stopping = 1;
}

/* Resolve a vendor DSO: try LD_LIBRARY_PATH dirs first, then common paths. */
static void *dlopen_vendor(const char *name) {
    void *h = dlopen(name, RTLD_LAZY | RTLD_GLOBAL);
    if (h) return h;
    const char *ld = getenv("LD_LIBRARY_PATH");
    char probe[512];
    if (ld) {
        char copy[512];
        snprintf(copy, sizeof copy, "%s", ld);
        for (char *dir = strtok(copy, ":"); dir; dir = strtok(NULL, ":")) {
            snprintf(probe, sizeof probe, "%s/%s", dir, name);
            h = dlopen(probe, RTLD_LAZY | RTLD_GLOBAL);
            if (h) return h;
        }
    }
    static const char *paths[] = {
        "/usr/local/lib", "/vendor/lib/utopia", "/vendor/lib",
        "/basic/lib", "/usr/lib", "/system/lib", 0
    };
    for (int i = 0; paths[i]; ++i) {
        snprintf(probe, sizeof probe, "%s/%s", paths[i], name);
        h = dlopen(probe, RTLD_LAZY | RTLD_GLOBAL);
        if (h) return h;
    }
    return 0;
}

int main(int argc, char **argv) {
    unsigned ctype = 16;
    int stream = 0, have_frames = 0, auto_type = 0;
    unsigned frames = 1;
    int capture = 0, attach = 0, available_only = 0;
    unsigned fw = 160, fh = 90;
    int swap_rb = 0;
    int i;
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--one-frame")) capture = 1;
        else if (!strcmp(argv[i], "--available")) available_only = 1;
        else if (!strcmp(argv[i], "--attach-display")) attach = 1;
        else if (!strcmp(argv[i], "--stream")) {
            if (i + 1 >= argc) return 2;
            stream = 1; capture = 1;
            frames = (unsigned)strtoul(argv[++i], 0, 10);
            /* 0 means stream forever, a count means that many frames. */
            have_frames = frames > 0;
        }
        else if (!strcmp(argv[i], "--type")) {
            if (i + 1 >= argc) return 2;
            ctype = (unsigned)strtoul(argv[++i], 0, 10);
        }
        else if (!strcmp(argv[i], "--auto")) auto_type = 1;
        else if (!strcmp(argv[i], "--size")) {
            if (i + 1 >= argc) return 2;
            unsigned w = 160, h = 90;
            if (sscanf(argv[++i], "%ux%u", &w, &h) != 2) return 2;
            fw = w ? w : 160; fh = h ? h : 90;
            /* the vendor call writes into a fixed 8 MiB buffer; reject
               sizes that would overflow it (e.g. --size 1920x1200).
               uint64_t so 32-bit ARM cannot wrap fw*fh*4 to zero. */
            if ((uint64_t)fw * fh * 4 > 8ull * 1024 * 1024) {
                fprintf(stderr, "--size %ux%u exceeds the 8 MiB frame buffer\n", fw, fh);
                return 2;
            }
         }
         else if (!strcmp(argv[i], "--bgr")) swap_rb = 1;
        else { fprintf(stderr, "usage: %s [--available|--attach-display|--one-frame|--stream FRAMES] [--type N] [--auto] [--size WxH] [--bgr]\n", argv[0]); return 2; }
    }
    attach = attach || capture;

    FILE *output = NULL;
    if (stream) {
        signal(SIGINT, stop_capture);
        signal(SIGTERM, stop_capture);
        int wire = dup(STDOUT_FILENO);
        if (wire < 0 || dup2(STDERR_FILENO, STDOUT_FILENO) < 0) return 1;
        output = fdopen(wire, "wb");
        if (!output) return 1;
    }

    void *mi = dlopen_vendor("libmi.so");
    void *hui = dlopen_vendor("libHui.so");
    if (!hui) { fprintf(stderr, "libHui: %s\n", dlerror()); return 1; }
    if (!mi) fprintf(stderr, "libmi: absent (attach skipped)\n");

    typedef int (*CapabilityGetter)(uint32_t *);
    CapabilityGetter capability = (CapabilityGetter)dlsym(hui, "HUI_ScreenCaptureGetCapability");
    if (!capability) { fprintf(stderr, "capability getter: %s\n", dlerror()); return 1; }
    uint32_t words[2] = {0, 0};
    int status = capability(words);
    printf("capability_status=%d words=0x%08x,0x%08x type=%u\n", status, words[0], words[1], ctype);
    if (status) return 1;

    typedef int (*DisplayInit)(const void *);
    if (attach && mi) {
        DisplayInit handle_init = (DisplayInit)dlsym(mi, "mi_hm_Init");
        uint32_t handle_config = 0;
        status = handle_init ? handle_init(&handle_config) : 1;
        printf("handle_init_status=%d\n", status);
        DisplayInit display_init = (DisplayInit)dlsym(mi, "MI_DISP_Init");
        if (!status) status = display_init ? display_init(NULL) : 1;
        printf("display_attach_status=%d\n", status);
    }

    typedef int (*Availability)(unsigned);
    Availability available = (Availability)dlsym(hui, "HUI_ScreenCaptureAvaliable");
    if (!available) { fprintf(stderr, "availability getter missing\n"); return 1; }

    if (auto_type) {
        /* probe 16 (composed), 1 (video main), 3 (osd); keep first available */
        static const unsigned order[] = {16, 1, 3};
        int ok = 0;
        for (unsigned k = 0; k < 3 && !ok; ++k) {
            unsigned t = order[k];
            if (words[0] & t) {
                if (available(t) == 0) { ctype = t; ok = 1; printf("auto_type=%u\n", t); }
            }
        }
        if (!ok) { fprintf(stderr, "no capture type available (words=0x%x)\n", words[0]); return 1; }
    } else if (capture || available_only) {
        status = available(ctype);
        printf("availability_status=%d type=%u\n", status, ctype);
        if (status) return 1;
    }

    if (!capture) { printf("available only\n"); return 0; }

    struct { void *pixels; uint32_t reserved, width, height; } request = {
        calloc(1, 8 * 1024 * 1024 + 4096), 0, fw, fh
    };
    typedef int (*Capture)(unsigned, void *);
    Capture get_frame = (Capture)dlsym(hui, "HUI_ScreenCapture");
    if (!request.pixels || !get_frame) { fprintf(stderr, "capture symbol missing\n"); return 1; }

    uint64_t sent = 0;
    double total_ms = 0;
    struct timespec begin, finish;
    clock_gettime(CLOCK_MONOTONIC, &begin);
    size_t rgbbytes = (size_t)fw * fh * 3;
    unsigned char *rgbbuf = malloc(rgbbytes);
    if (!rgbbuf) { fprintf(stderr, "out of memory\n"); return 1; }
    for (uint64_t frame = 0; !stopping && (!have_frames || frame < frames); ++frame) {
        struct timespec start, end;
        clock_gettime(CLOCK_MONOTONIC, &start);
        if (frame) {
            status = available(ctype);
            if (status) { fprintf(stderr, "availability_status=%d\n", status); break; }
        }
        request.width = fw; request.height = fh;
        memset(request.pixels, 0, rgbbytes / 3 * 4);
        status = get_frame(ctype, &request);
        clock_gettime(CLOCK_MONOTONIC, &end);
        double elapsed = (end.tv_sec - start.tv_sec) * 1000.0 + (end.tv_nsec - start.tv_nsec) / 1e6;
        total_ms += elapsed;
        if (!stream || status) fprintf(stderr, "capture_status=%d dimensions=%ux%u elapsed_ms=%.2f\n", status, request.width, request.height, elapsed);
        if (stream) {
            /* A frame that arrives in the wrong size is unusable for the
             * engine, but on some firmwares the dimensions reported while
             * streaming differ from the probed ones; keep retrying until at
             * least one good frame went out, then treat it as fatal. */
            if (status) {
                if (sent) { status = 3; break; }
                continue;
            }
        } else if (status || request.width != fw || request.height != fh) {
            status = 1;
            break;
        }
        const unsigned char *pixels = request.pixels;
        unsigned alpha = 0;
        for (unsigned px = 0; px < fw * fh; ++px) {
            unsigned char r = pixels[4*px+2], g = pixels[4*px+1], b = pixels[4*px+0];
            if (swap_rb) { unsigned char t = r; r = b; b = t; }
            rgbbuf[3*px] = r; rgbbuf[3*px+1] = g; rgbbuf[3*px+2] = b;
            alpha += pixels[4*px+3] != 0;
        }
        if (!alpha) { fprintf(stderr, "capture returned no valid alpha samples\n"); status = 1; break; }
        if (stream && (fwrite(rgbbuf, 1, rgbbytes, output) != rgbbytes || fflush(output))) { status = 1; break; }
        ++sent;
        if (!stream) { printf("valid_alpha_samples=%u\n", alpha); break; }
        start.tv_nsec += 50000000;
        if (start.tv_nsec >= 1000000000) { start.tv_nsec -= 1000000000; ++start.tv_sec; }
        while (!stopping && clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &start, NULL) == EINTR) {}
    }
    clock_gettime(CLOCK_MONOTONIC, &finish);
    double seconds = finish.tv_sec - begin.tv_sec + (finish.tv_nsec - begin.tv_nsec) / 1e9;
    if (sent) fprintf(stderr, "frames=%" PRIu64 " average_capture_ms=%.2f fps=%.2f\n", sent, total_ms / sent, sent / seconds);
    free(request.pixels);
    free(rgbbuf);
    if (output) fclose(output);
    return status == 3 ? 3 : status != 0;
}
