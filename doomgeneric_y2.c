/* Minimal y2_save boot test for DoomGeneric on Y2Linux. */
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "doomgeneric.h"
#include "doomkeys.h"
#include "doomstat.h"
#include "y2program.h"

static y2_program *prog;
static struct { int pressed; unsigned char key; } queue[64];
static unsigned head, tail;
static unsigned char wheel_key;
static int64_t wheel_until;

static void save_stage(const char *msg) {
    if (!prog || !msg) return;
    char buf[160];
    int n = snprintf(buf, sizeof buf, "stage=%s errno=%d (%s) w=%d h=%d\n",
                     msg, errno, strerror(errno), y2_width(prog), y2_height(prog));
    if (n > 0) {
        y2_save(prog, "boot.txt", buf, (size_t)n);
    }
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
    case Y2_VOLUME_UP:   push(pressed, 'y'); break;
    case Y2_BACK:        push(pressed, KEY_ESCAPE); break;
    }
}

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

void DG_Init(void) {
    save_stage("DG_Init");
}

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
            ssize_t w = write(dst_fd, buf + off, (
