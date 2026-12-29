#define DOOMGENERIC_RESX 480
#define DOOMGENERIC_RESY 360

#include <stdint.h>
#include <time.h>
#include "doomgeneric.h"
#include "y2program.h"

static y2_program *g_prog = NULL;

void DG_Init(void) {
    g_prog = y2_open();
}

void DG_DrawFrame(void) {
    if (!g_prog || !y2_lit(g_prog) || !DG_ScreenBuffer) return;
    /* Blit DG_ScreenBuffer (480x360 uint32_t) into your y2_program surface */
    y2_present(g_prog);
}

void DG_SleepMs(uint32_t ms) {
    if (!g_prog) return;
    (void)y2_wait(g_prog, (int)ms);
}

uint32_t DG_GetTicksMs(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}

int DG_GetKey(int *pressed, unsigned char *key) {
    (void)pressed;
    (void)key;
    /* Map Y2 wheel/button events from y2_wait(g_prog, 0) to Doom key codes */
    return 0;
}

void DG_SetWindowTitle(const char *title) {
    (void)title;
}