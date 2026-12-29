/* DoomGeneric on Y2Linux. The WAD goes in the root of the SD card or Internal Storage. */
#include <stdio.h>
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
    for (int y = 0; y < h; y++) {
        const pixel_t *src = DG_ScreenBuffer + y * DOOMGENERIC_RESY / h * DOOMGENERIC_RESX;
        for (int x = 0; x < w; x++)
            *dst++ = src[x * DOOMGENERIC_RESX / w] & 0xffffff;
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

/* Give Doom a path, ending in the WAD's name, to a file the player opened for us. */
static const char *find_wad(void) {
    static const char *names[] = { "doom1.wad", "doom.wad", "doom2.wad", "freedoom1.wad", "freedoom2.wad" };
    static const char *places[] = { "sd", "internal" };
    static char path[64];
    for (int p = 0; p < 2; p++)
        for (int n = 0; n < 5; n++) {
            char name[64], target[32];
            snprintf(name, sizeof name, "%s/%s", places[p], names[n]);
            int fd = y2_open_file(prog, name);
            if (fd < 0) continue;
            snprintf(target, sizeof target, "/proc/self/fd/%d", fd);
            snprintf(path, sizeof path, "/tmp/%s", names[n]);
            unlink(path);
            if (!symlink(target, path)) return path;
            close(fd);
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
