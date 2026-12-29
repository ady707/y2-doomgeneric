#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "doomgeneric.h"
#include "y2program.h"

#define KEY_QUEUE_SIZE 64

/* Standard Doom key codes */
#define DOOM_KEY_RIGHTARROW 0xae
#define DOOM_KEY_LEFTARROW  0xaa
#define DOOM_KEY_UPARROW    0xac
#define DOOM_KEY_DOWNARROW  0xad
#define DOOM_KEY_ENTER      13
#define DOOM_KEY_ESCAPE     27
#define DOOM_KEY_FIRE       0xa3 /* RCTRL */
#define DOOM_KEY_USE        32   /* SPACE */

typedef struct {
    int pressed;
    unsigned char key;
} queued_key_t;

static y2_program *g_prog = NULL;
static queued_key_t g_key_queue[KEY_QUEUE_SIZE];
static int g_key_head = 0;
static int g_key_tail = 0;
static bool g_should_exit = false;

static void push_key(int pressed, unsigned char key) {
    int next = (g_key_tail + 1) % KEY_QUEUE_SIZE;
    if (next == g_key_head) {
        return;
    }
    g_key_queue[g_key_tail].pressed = pressed;
    g_key_queue[g_key_tail].key = key;
    g_key_tail = next;
}

static unsigned char map_y2_button(int button) {
    switch (button) {
        case Y2_WHEEL_BACK: return DOOM_KEY_UPARROW;
        case Y2_WHEEL_ON:   return DOOM_KEY_DOWNARROW;
        case Y2_PREVIOUS:   return DOOM_KEY_LEFTARROW;
        case Y2_NEXT:       return DOOM_KEY_RIGHTARROW;
        case Y2_SELECT:     return DOOM_KEY_ENTER;
        case Y2_PLAY:       return DOOM_KEY_FIRE;
        case Y2_VOLUME_UP:  return DOOM_KEY_USE;
        case Y2_BACK:       return DOOM_KEY_ESCAPE;
        default:            return 0;
    }
}

static void check_wad_paths(y2_program *prog) {
    static const char *const sdk_wads[] = {
        "sd/doom1.wad",
        "sd/doom.wad",
        "sd/doom2.wad",
        "internal/doom1.wad",
        "internal/doom.wad",
        "internal/doom2.wad"
    };

    for (size_t i = 0; i < sizeof(sdk_wads) / sizeof(sdk_wads[0]); ++i) {
        int fd = y2_open_file(prog, sdk_wads[i]);
        if (fd >= 0) {
            fprintf(stderr, "Found IWAD via y2_open_file: %s\n", sdk_wads[i]);
            close(fd);
            return;
        }
    }

    static const char *const posix_dirs[] = {
        ".",
        "/mnt/sdcard",
        "/sdcard",
        "/media/sdcard",
        "/mnt/extsd"
    };
    static const char *const wad_names[] = {
        "doom1.wad",
        "doom.wad",
        "doom2.wad"
    };

    for (size_t d = 0; d < sizeof(posix_dirs) / sizeof(posix_dirs[0]); ++d) {
        for (size_t w = 0; w < sizeof(wad_names) / sizeof(wad_names[0]); ++w) {
            char path[512];
            snprintf(path, sizeof(path), "%s/%s", posix_dirs[d], wad_names[w]);
            if (access(path, R_OK) == 0) {
                fprintf(stderr, "Found IWAD at %s\n", path);
                if (strcmp(posix_dirs[d], ".") != 0) {
                    (void)chdir(posix_dirs[d]);
                }
                return;
            }
        }
    }

    fprintf(stderr, "Warning: no IWAD found in sd/, internal/, or standard mount paths\n");
}

static void pump_events(int timeout_ms) {
    if (!g_prog || g_should_exit) {
        return;
    }

    int remaining = timeout_ms;
    int64_t start_ms = y2_ms();

    for (;;) {
        int wait_ms = (timeout_ms < 0) ? -1 : remaining;
        y2_event ev = y2_wait(g_prog, wait_ms);

        if (ev.kind == Y2_NOTHING) {
            break;
        } else if (ev.kind == Y2_PRESSED) {
            unsigned char k = map_y2_button(ev.button);
            if (k != 0) {
                push_key(1, k);
            }
        } else if (ev.kind == Y2_RELEASED) {
            unsigned char k = map_y2_button(ev.button);
            if (k != 0) {
                push_key(0, k);
            }
        } else if (ev.kind == Y2_REDRAW) {
            DG_DrawFrame();
        } else if (ev.kind == Y2_END) {
            g_should_exit = true;
            y2_close(g_prog);
            g_prog = NULL;
            _exit(0);
        }

        if (timeout_ms <= 0) {
            break;
        }

        int64_t elapsed = y2_ms() - start_ms;
        if (elapsed >= (int64_t)timeout_ms) {
            break;
        }
        remaining = timeout_ms - (int)elapsed;
    }
}

void DG_Init(void) {
    g_prog = y2_open();
    if (!g_prog) {
        fprintf(stderr, "y2_open failed: %s\n", strerror(errno));
        exit(1);
    }
    check_wad_paths(g_prog);
}

void DG_DrawFrame(void) {
    if (!g_prog || g_should_exit || !DG_ScreenBuffer || !y2_lit(g_prog)) {
        return;
    }

    uint32_t *dst = y2_pixels(g_prog);
    int dst_w = y2_width(g_prog);
    int dst_h = y2_height(g_prog);
    if (!dst || dst_w <= 0 || dst_h <= 0) {
        return;
    }

    int copy_w = (DOOMGENERIC_RESX < dst_w) ? DOOMGENERIC_RESX : dst_w;
    int copy_h = (DOOMGENERIC_RESY < dst_h) ? DOOMGENERIC_RESY : dst_h;

    for (int y = 0; y < copy_h; ++y) {
        const pixel_t *src_row = DG_ScreenBuffer + ((size_t)y * DOOMGENERIC_RESX);
        uint32_t *dst_row = dst + ((size_t)y * (size_t)dst_w);
        for (int x = 0; x < copy_w; ++x) {
#ifdef CMAP256
            dst_row[x] = (uint32_t)src_row[x];
#else
            dst_row[x] = (uint32_t)src_row[x] & 0x00FFFFFFu;
#endif
        }
    }

    (void)y2_present(g_prog);
}

void DG_SleepMs(uint32_t ms) {
    if (!g_prog || g_should_exit) {
        return;
    }
    pump_events((int)ms);
}

uint32_t DG_GetTicksMs(void) {
    return (uint32_t)y2_ms();
}

int DG_GetKey(int *pressed, unsigned char *key) {
    if (g_prog && !g_should_exit) {
        pump_events(0);
    }

    if (g_key_head == g_key_tail) {
        return 0;
    }

    queued_key_t item = g_key_queue[g_key_head];
    g_key_head = (g_key_head + 1) % KEY_QUEUE_SIZE;

    if (pressed) {
        *pressed = item.pressed;
    }
    if (key) {
        *key = item.key;
    }
    return 1;
}

void DG_SetWindowTitle(const char *title) {
    (void)title;
}
