/* DoomGeneric on Y2Linux. The WAD goes in the root of the SD card or Internal Storage. */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "doomgeneric.h"
#include "doomkeys.h"
#include "doomstat.h"
#include "y2program.h"

static y2_program *prog;
static struct { int pressed; unsigned char key; } queue[64];
static unsigned head, tail;
static unsigned char wheel_key;      /* the wheel has no release: we send one later */
static int64_t wheel_until;
static unsigned long tick_count;
static unsigned long frame_count;

static void dlog(const char *fmt, ...) {
    FILE *f = fopen("/tmp/doom.log", "a");
    va_list ap;

    if (f) {
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fputc('\n', f);
        fflush(f);
        fclose(f);
    }

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

static void push(int pressed, unsigned char key) {
    if (!key || tail - head >= 64) return;
    queue[tail % 64].pressed = pressed;
    queue[tail++ % 64].key = key;
}

static void button(int pressed, int b) {
    if (b == Y2_WHEEL_BACK || b == Y2_WHEEL_ON) {
        if (!pressed) return;
        bool back = b == Y2_WHEEL_BACK;
        unsigned char k = menuactive ? (back ? KEY_UPARROW : KEY_DOWNARROW)
                                     : (back ? KEY_LEFTARROW : KEY_RIGHTARROW);
        if (wheel_key != k) { push(0, wheel_key); push(1, k); wheel_key = k; }
        wheel_until = y2_ms() + 120;
        return;
    }
    switch (b) {
    case Y2_PLAY:        push(pressed, KEY_UPARROW); break;
    case Y2_VOLUME_DOWN: push(pressed, KEY_DOWNARROW); break;
    case Y2_NEXT:        push(pressed, KEY_FIRE); break;
    case Y2_PREVIOUS:    push(pressed, KEY_USE); break;
    case Y2_SELECT:      push(pressed, KEY_ENTER); push(pressed, KEY_FIRE); break;
    case Y2_VOLUME_UP:   push(pressed, 'y'); break;   /* answers "quit?" prompts */
    case Y2_BACK:        push(pressed, KEY_ESCAPE); break;
    }
}

/* Handle events, waiting at most ms. */
static void pump(int ms) {
    int64_t until = y2_ms() + ms;
    for (;;) {
        int64_t left = until - y2_ms();
        y2_event e = y2_wait(prog, left > 0 ? (int)left : 0);
        if (e.kind == Y2_END) {
            dlog("pump: Y2_END");
            y2_close(prog);
            _exit(0);
        }
        if (e.kind == Y2_PRESSED) button(1, e.button);
        if (e.kind == Y2_RELEASED) button(0, e.button);
        if (e.kind == Y2_REDRAW) DG_DrawFrame();
        if (e.kind == Y2_NOTHING && y2_ms() >= until) return;
    }
}

void DG_Init(void) {
    dlog("DG_Init: prog=%p res=%dx%d y2=%dx%d",
         (void *)prog, DOOMGENERIC_RESX, DOOMGENERIC_RESY,
         prog ? y2_width(prog) : -1, prog ? y2_height(prog) : -1);
}

void DG_DrawFrame(void) {
    frame_count++;
    if (frame_count <= 5 || (frame_count % 100) == 0) {
        dlog("DG_DrawFrame #%lu: buf=%p lit=%d",
             frame_count, (void *)DG_ScreenBuffer, prog ? (int)y2_lit(prog) : -1);
    }
    if (!DG_ScreenBuffer || !y2_lit(prog)) return;
    uint32_t *dst = y2_pixels(prog);
    int w = y2_width(prog), h = y2_height(prog);
    if (!dst || w <= 0 || h <= 0) {
        dlog("DG_DrawFrame: bad target dst=%p w=%d h=%d", (void *)dst, w, h);
        return;
    }

    for (int y = 0; y < h; y++) {
        int sy = (DOOMGENERIC_RESY > 0) ? (y * DOOMGENERIC_RESY / h) : 0;
        if (sy >= DOOMGENERIC_RESY) sy = DOOMGENERIC_RESY - 1;
        const pixel_t *src = DG_ScreenBuffer + (size_t)sy * DOOMGENERIC_RESX;
        for (int x = 0; x < w; x++) {
            int sx = (DOOMGENERIC_RESX > 0) ? (x * DOOMGENERIC_RESX / w) : 0;
            if (sx >= DOOMGENERIC_RESX) sx = DOOMGENERIC_RESX - 1;
            *dst++ = src[sx] & 0xffffff;
        }
    }
    int pres = y2_present(prog);
    if (frame_count <= 5) {
        dlog("DG_DrawFrame #%lu: y2_present=%d", frame_count, pres);
    }
}

void DG_SleepMs(uint32_t ms) { pump((int)ms); }
uint32_t DG_GetTicksMs(void) { return (uint32_t)y2_ms(); }
void DG_SetWindowTitle(const char *title) { (void)title; }

int DG_GetKey(int *pressed, unsigned char *key) {
    pump(0);
    if (wheel_key && y2_ms() >= wheel_until) { push(0, wheel_key); wheel_key = 0; }
    if (head == tail) return 0;
    *pressed = queue[head % 64].pressed;
    *key = queue[head++ % 64].key;
    return 1;
}

static int copy_fd_to_file(int src_fd, const char *dst_path, size_t *out_size) {
    int dst_fd = open(dst_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (dst_fd < 0) {
        dlog("copy_fd_to_file: open(%s) failed errno=%d (%s)", dst_path, errno, strerror(errno));
        return -1;
    }

    uint8_t buf[16384];
    size_t total = 0;
    for (;;) {
        ssize_t n = read(src_fd, buf, sizeof buf);
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            dlog("copy_fd_to_file: read failed errno=%d (%s)", errno, strerror(errno));
            close(dst_fd);
            unlink(dst_path);
            return -1;
        }
        size_t off = 0;
        while (off < (size_t)n) {
            ssize_t w = write(dst_fd, buf + off, (size_t)n - off);
            if (w <= 0) {
                if (w < 0 && errno == EINTR) continue;
                dlog("copy_fd_to_file: write failed errno=%d (%s)", errno, strerror(errno));
                close(dst_fd);
                unlink(dst_path);
                return -1;
            }
            off += (size_t)w;
        }
        total += (size_t)n;
    }

    if (close(dst_fd) != 0) {
        dlog("copy_fd_to_file: close failed errno=%d (%s)", errno, strerror(errno));
        unlink(dst_path);
        return -1;
    }
    if (out_size) *out_size = total;
    return total >= 4 ? 0 : -1;
}

static const char *find_wad(void) {
    static const char *names[] = {
        "doom1.wad", "doom.wad", "doom2.wad", "freedoom1.wad", "freedoom2.wad"
    };
    static const char *places[] = { "sd", "internal" };
    static char path[64];

    for (int p = 0; p < 2; p++) {
        for (int n = 0; n < 5; n++) {
            char name[64];
            snprintf(name, sizeof name, "%s/%s", places[p], names[n]);
            int fd = y2_open_file(prog, name);
            if (fd < 0) continue;

            dlog("find_wad: opened %s (fd=%d)", name, fd);
            snprintf(path, sizeof path, "/tmp/%s", names[n]);
            size_t copied = 0;
            int ok = copy_fd_to_file(fd, path, &copied);
            close(fd);
            dlog("find_wad: copy %s -> %s ok=%d copied=%zu", name, path, ok, copied);

            if (ok == 0) {
                FILE *f = fopen(path, "rb");
                char hdr[4] = {0};
                size_t r = f ? fread(hdr, 1, 4, f) : 0;
                if (f) fclose(f);

                if (r == 4 && copied >= 1024 &&
                    (memcmp(hdr, "IWAD", 4) == 0 || memcmp(hdr, "PWAD", 4) == 0)) {
                    dlog("WAD %s -> %s (%zu bytes, hdr=%.4s)", name, path, copied, hdr);
                    return path;
                }
                dlog("find_wad: invalid WAD r=%zu copied=%zu hdr=%.4s", r, copied, hdr);
                unlink(path);
            }
        }
    }
    dlog("find_wad: no valid WAD found");
    return NULL;
}

int main(void) {
    unlink("/tmp/doom.log");
    dlog("main: start");

    if (!(prog = y2_open())) {
        dlog("main: y2_open failed errno=%d (%s)", errno, strerror(errno));
        perror("y2_open");
        return 1;
    }
    dlog("main: y2_open ok w=%d h=%d", y2_width(prog), y2_height(prog));

    const char *wad = find_wad();
    if (!wad) {
        y2_fill(prog, 0, 0, y2_width(prog), y2_height(prog), 0);
        y2_text(prog, 20, 100, "No WAD found.", 0xffffff);
        y2_text(prog, 20, 140, "Put doom1.wad on the SD card. Hold Back to leave.", 0xffffff);
        y2_present(prog);
        for (;;) {
            y2_event e = y2_wait(prog, -1);
            if (e.kind == Y2_END) { y2_close(prog); return 0; }
            if (e.kind == Y2_REDRAW) y2_present(prog);
        }
    }

    if (chdir("/tmp")) {
        dlog("main: chdir(/tmp) failed errno=%d (%s)", errno, strerror(errno));
        perror("chdir");   /* config and savegames: temporary */
    }

    static char *args[] = { "doom", "-iwad", NULL, NULL };
    args[2] = (char *)wad;
    dlog("main: calling doomgeneric_Create(-iwad %s)", args[2]);
    doomgeneric_Create(3, args);
    dlog("main: doomgeneric_Create returned; entering tick loop");

    for (;;) {
        tick_count++;
        if (tick_count <= 5 || (tick_count % 500) == 0) {
            dlog("main: tick %lu", tick_count);
        }
        doomgeneric_Tick();
    }
}
