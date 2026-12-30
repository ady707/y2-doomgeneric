/* DoomGeneric on Y2Linux. The WAD goes in the root of the SD card or Internal Storage. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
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

/* Text on a black screen. */
static void message(const char *title, const char *text) {
    y2_fill(prog, 0, 0, y2_width(prog), y2_height(prog), 0);
    y2_text(prog, 12, 20, title, 0xffffff);
    int y = 70;
    while (*text && y < y2_height(prog) - 30) {
        char line[128];
        size_t n = strcspn(text, "\n"), fit = y2_text_fit(text, y2_width(prog) - 24, Y2_NORMAL);
        if (fit && fit < n) n = fit;
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, text, n);
        line[n] = 0;
        y2_text(prog, 12, y, line, 0xcccccc);
        y += y2_line_height(Y2_NORMAL);
        text += n;
        if (*text == '\n') text++;
    }
    y2_present(prog);
}

static void hold(void) {   /* keep a message up until the player ends us */
    for (;;) {
        y2_event e = y2_wait(prog, -1);
        if (e.kind == Y2_END) _exit(0);
        if (e.kind == Y2_REDRAW) y2_present(prog);
    }
}

/* Show the end of what Doom printed. */
static void failed(const char *why) {
    static char log[401];
    fflush(NULL);
    int fd = open("log.txt", O_RDONLY);
    if (fd >= 0) {
        off_t end = lseek(fd, 0, SEEK_END);
        lseek(fd, end > 400 ? end - 400 : 0, SEEK_SET);
        ssize_t n = read(fd, log, 400);
        log[n > 0 ? n : 0] = 0;
    }
    char *p = log + strlen(log);
    while (p > log && p[-1] == '\n') *--p = 0;
    for (int lines = 0; p > log; p--)
        if (p[-1] == '\n' && ++lines == 3) break;   /* the last three lines */
    message(why, p);
    hold();
}

static void on_end(int status, void *unused) {
    (void)unused;
    if (status) failed("Doom stopped with an error:");
}

static void on_crash(int sig) {
    signal(sig, SIG_DFL);
    failed(sig == SIGSEGV ? "Doom crashed (SIGSEGV)" : sig == SIGBUS ? "Doom crashed (SIGBUS)" : "Doom crashed");
}

/* Copy a WAD from the player into our own folder: we may only read it through the descriptor. */
static const char *find_wad(void) {
    static const char *names[] = { "doom1.wad", "doom.wad", "doom2.wad", "freedoom1.wad", "freedoom2.wad" };
    static const char *places[] = { "sd", "internal" };
    for (int p = 0; p < 2; p++)
        for (int n = 0; n < 5; n++) {
            char name[64];
            snprintf(name, sizeof name, "%s/%s", places[p], names[n]);
            int in = y2_open_file(prog, name);
            if (in < 0) continue;
            struct stat from, to;
            if (!fstat(in, &from) && !stat(names[n], &to) && from.st_size == to.st_size) {
                close(in);
                return names[n];
            }
            message("Loading...", names[n]);
            static char buf[65536];
            int out = open("wad.part", O_WRONLY | O_CREAT | O_TRUNC, 0600);
            ssize_t got = -1;
            while (out >= 0 && (got = read(in, buf, sizeof buf)) > 0)
                if (write(out, buf, got) != got) { got = -1; break; }
            close(in);
            if (out < 0 || close(out) || got < 0 || rename("wad.part", names[n])) {
                message("Could not copy the WAD", strerror(errno));
                hold();
            }
            return names[n];
        }
    return NULL;
}

int main(void) {
    if (!(prog = y2_open())) { perror("y2_open"); return 1; }
    const char *data = getenv("Y2_PROGRAM_DATA");   /* ours to write, and kept */
    if (chdir(data ? data : "/tmp")) { message("No data folder", strerror(errno)); hold(); }
    const char *wad = find_wad();
    if (!wad) {
        message("No WAD found.", "Put doom1.wad on the SD card. Hold Back to leave.");
        hold();
    }
    if (freopen("log.txt", "w", stderr) && freopen("log.txt", "a", stderr)) setvbuf(stderr, NULL, _IONBF, 0);
    if (freopen("log.txt", "a", stdout)) setvbuf(stdout, NULL, _IONBF, 0);
    on_exit(on_end, NULL);
    signal(SIGSEGV, on_crash);
    signal(SIGBUS, on_crash);
    signal(SIGABRT, on_crash);
    signal(SIGFPE, on_crash);
    static char *args[] = { "doom", "-iwad", NULL, NULL };
    args[2] = (char *)wad;
    doomgeneric_Create(3, args);
    for (;;) doomgeneric_Tick();
}
