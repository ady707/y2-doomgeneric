/* DoomGeneric on Y2Linux. The WAD goes in the root of the SD card or Internal Storage. */
#include <errno.h>
#include <fcntl.h>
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
        if (e.kind == Y2_END) { y2_close(prog); _exit(0); }
        if (e.kind == Y2_PRESSED) button(1, e.button);
        if (e.kind == Y2_RELEASED) button(0, e.button);
        if (e.kind == Y2_REDRAW) DG_DrawFrame();
        if (e.kind == Y2_NOTHING && y2_ms() >= until) return;
    }
}

void DG_Init(void) {}   /* main() has opened the screen */

void DG_DrawFrame(void) {
    if (!DG_ScreenBuffer || !y2_lit(prog)) return;
    uint32_t *dst = y2_pixels(prog);
    int w = y2_width(prog), h = y2_height(prog);
    if (!dst || w <= 0 || h <= 0) return;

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
    y2_present(prog);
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
    if (dst_fd < 0) return -1;

    uint8_t buf[16384];
    size_t total = 0;
    for (;;) {
        ssize_t n = read(src_fd, buf, sizeof buf);
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            close(dst_fd);
            unlink(dst_path);
            return -1;
        }
        size_t off = 0;
        while (off < (size_t)n) {
            ssize_t w = write(dst_fd, buf + off, (size_t)n - off);
            if (w <= 0) {
                if (w < 0 && errno == EINTR) continue;
                close(dst_fd);
                unlink(dst_path);
                return -1;
            }
            off += (size_t)w;
        }
        total += (size_t)n;
    }

    close(dst_fd);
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

            snprintf(path, sizeof path, "/tmp/%s", names[n]);
            size_t copied = 0;
            int ok = copy_fd_to_file(fd, path, &copied);
            close(fd);

            if (ok == 0) {
                FILE *f = fopen(path, "rb");
                char hdr[4] = {0};
                size_t r = f ? fread(hdr, 1, 4, f) : 0;
                if (f) fclose(f);

                if (r == 4 && copied >= 1024 &&
                    (memcmp(hdr, "IWAD", 4) == 0 || memcmp(hdr, "PWAD", 4) == 0)) {
                    fprintf(stderr, "WAD %s -> %s (%zu bytes, hdr=%.4s)\n",
                            name, path, copied, hdr);
                    return path;
                }
                unlink(path);
            }
        }
    }
    return NULL;
}

int main(void) {
    if (!(prog = y2_open())) { perror("y2_open"); return 1; }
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
    if (chdir("/tmp")) perror("chdir");   /* config and savegames: temporary */
    static char *args[] = { "doom", "-iwad", NULL, NULL };
    args[2] = (char *)wad;
    doomgeneric_Create(3, args);
    for (;;) doomgeneric_Tick();
}
