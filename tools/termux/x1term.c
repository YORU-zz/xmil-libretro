/* x1term - text-only libretro frontend for the patched xmil core.
 *
 * Runs the core without RetroArch and draws only the X1 text plane
 * (TRAM) as terminal characters with ANSI escapes. GRAM is still
 * emulated inside the core; it is simply not displayed, so
 * graphics programs keep running with correct state.
 *
 * Requires a core exporting xmil_get_text_screen() (this fork).
 * Sound is out of scope for v1. PCG glyphs fall back to the
 * standard ANK glyph of the same code (or '?').
 *
 * Usage:
 *   x1term [options] <disk-or-tape-image>
 *     --core PATH     core .so (default: ./x1_libretro.so, then
 *                     $X1TERM_CORE, then next to this binary)
 *     --system DIR    system directory (IPLROM.X1 / FNT0808.X1)
 *     --frames N      headless: run N frames and exit
 *     --keys TEXT     headless: type TEXT (\\n = Enter) after boot
 *     --dump          headless: print final text screen as plain text
 *   Keys: Ctrl+] quit, Ctrl+O swap disk image (prompt).
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <dlfcn.h>
#include <unistd.h>
#include <termios.h>
#include <fcntl.h>
#include <time.h>
#include <limits.h>
#include <libgen.h>

/* --- minimal libretro ABI (subset) --- */
typedef bool (*retro_environment_t)(unsigned, void *);
typedef void (*retro_video_refresh_t)(const void *, unsigned, unsigned, size_t);
typedef void (*retro_audio_sample_t)(int16_t, int16_t);
typedef size_t (*retro_audio_sample_batch_t)(const int16_t *, size_t);
typedef void (*retro_input_poll_t)(void);
typedef int16_t (*retro_input_state_t)(unsigned, unsigned, unsigned, unsigned);
struct retro_game_info { const char *path; const void *data; size_t size; const char *meta; };
struct retro_variable { const char *key; const char *value; };
struct retro_log_callback { void (*log)(int, const char *, ...); };
struct retro_disk_control_callback {
    bool (*set_eject_state)(bool);
    bool (*get_eject_state)(void);
    unsigned (*get_image_index)(void);
    bool (*set_image_index)(unsigned);
    unsigned (*get_num_images)(void);
    bool (*replace_image_index)(unsigned, const struct retro_game_info *);
    bool (*add_image_index)(void);
};
#define RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY 9
#define RETRO_ENVIRONMENT_SET_PIXEL_FORMAT 10
#define RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS 11
#define RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK 12
#define RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE 13
#define RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME 18
#define RETRO_ENVIRONMENT_GET_VARIABLE 15
#define RETRO_ENVIRONMENT_SET_VARIABLES 16
#define RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE 17
#define RETRO_ENVIRONMENT_SET_CONTROLLER_INFO 35
#define RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY 31
#define RETRO_ENVIRONMENT_GET_CONTENT_DIRECTORY 30
#define RETRO_ENVIRONMENT_GET_LOG_INTERFACE 27
#define RETRO_ENVIRONMENT_GET_CAN_DUPE 3
#define RETRO_ENVIRONMENT_SET_MESSAGE 6
#define RETRO_ENVIRONMENT_SET_GEOMETRY 37
#define RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION 52
#define RETRO_ENVIRONMENT_GET_LANGUAGE 39
#define RETRO_DEVICE_KEYBOARD 3

static const char *sysdir = ".";
static const char *savedir = ".";
static uint8_t key_state[512];
static struct retro_disk_control_callback disk_cb;
static int have_disk_cb;

static void log_fn(int level, const char *fmt, ...) {
    (void)level;
    va_list va; va_start(va, fmt);
    vfprintf(stderr, fmt, va);
    va_end(va);
}
static bool env_cb(unsigned cmd, void *data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *(const char **)data = sysdir; return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = savedir; return true;
    case RETRO_ENVIRONMENT_GET_CONTENT_DIRECTORY:
        *(const char **)data = "."; return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE:
        ((struct retro_variable *)data)->value = NULL; return false;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = false; return true;
    case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE:
        disk_cb = *(struct retro_disk_control_callback *)data;
        have_disk_cb = 1; return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback *)data)->log = log_fn; return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        *(unsigned *)data = 1; return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE: *(unsigned *)data = 0; return true;
    case RETRO_ENVIRONMENT_SET_VARIABLES:
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
    case RETRO_ENVIRONMENT_SET_MESSAGE:
    case RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK:
        return true;
    default: return false;
    }
}
static void video_cb(const void *d, unsigned w, unsigned h, size_t p) {
    (void)d; (void)w; (void)h; (void)p; /* text plane only */
}
static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *d, size_t n) { (void)d; return n; }
static void poll_cb(void) {}
static int16_t input_cb(unsigned port, unsigned device, unsigned index, unsigned id) {
    (void)port; (void)index;
    if (device == RETRO_DEVICE_KEYBOARD && id < 512)
        return key_state[id] ? 1 : 0;
    return 0;
}

/* --- core symbols --- */
static void *core_handle;
static void (*p_retro_init)(void);
static void (*p_retro_deinit)(void);
static void (*p_retro_run)(void);
static bool (*p_retro_load_game)(const struct retro_game_info *);
static void (*p_retro_unload_game)(void);
static int (*p_get_text)(unsigned char *, int, int *, int *);

#define LOAD_SYM(var, name) do { \
    *(void **)&(var) = dlsym(core_handle, name); \
    if (!(var)) { fprintf(stderr, "x1term: core lacks %s\n", name); return -1; } \
} while (0)

static int load_core(const char *path) {
    core_handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!core_handle) {
        fprintf(stderr, "x1term: dlopen %s: %s\n", path, dlerror());
        return -1;
    }
    void (*set_env)(retro_environment_t);
    void (*set_video)(retro_video_refresh_t);
    void (*set_audio)(retro_audio_sample_t);
    void (*set_batch)(retro_audio_sample_batch_t);
    void (*set_poll)(retro_input_poll_t);
    void (*set_input)(retro_input_state_t);
    LOAD_SYM(set_env, "retro_set_environment");
    LOAD_SYM(set_video, "retro_set_video_refresh");
    LOAD_SYM(set_audio, "retro_set_audio_sample");
    LOAD_SYM(set_batch, "retro_set_audio_sample_batch");
    LOAD_SYM(set_poll, "retro_set_input_poll");
    LOAD_SYM(set_input, "retro_set_input_state");
    LOAD_SYM(p_retro_init, "retro_init");
    LOAD_SYM(p_retro_deinit, "retro_deinit");
    LOAD_SYM(p_retro_run, "retro_run");
    LOAD_SYM(p_retro_load_game, "retro_load_game");
    LOAD_SYM(p_retro_unload_game, "retro_unload_game");
    *(void **)&p_get_text = dlsym(core_handle, "xmil_get_text_screen");
    if (!p_get_text) {
        fprintf(stderr,
            "x1term: this core does not export xmil_get_text_screen();\n"
            "        rebuild the patched xmil core (see README.md).\n");
        return -1;
    }
    set_env(env_cb); set_video(video_cb); set_audio(audio_cb);
    set_batch(audio_batch_cb); set_poll(poll_cb); set_input(input_cb);
    return 0;
}

/* --- key injection: press for a few frames, then release --- */
#define RK_SHIFT 304
#define RK_CTRL 306
#define RK_ALT 308
struct key_event { int frame; int key; int down; };
#define MAX_EVENTS 8192
static struct key_event events[MAX_EVENTS];
static int ev_head, ev_tail; /* ring, frames are absolute */

static void schedule(int frame, int key, int down) {
    int next = (ev_tail + 1) % MAX_EVENTS;
    if (next == ev_head) return;
    events[ev_tail].frame = frame;
    events[ev_tail].key = key;
    events[ev_tail].down = down;
    ev_tail = next;
}
static void apply_events(int frame) {
    while (ev_head != ev_tail && events[ev_head].frame <= frame) {
        int k = events[ev_head].key;
        if (k >= 0 && k < 512) key_state[k] = events[ev_head].down ? 1 : 0;
        ev_head = (ev_head + 1) % MAX_EVENTS;
    }
}
/* type one character starting at frame; returns next free frame */
static int type_char(int frame, unsigned char ch) {
    int key = -1, shift = 0, ctrl = 0;
    if (ch >= 'a' && ch <= 'z') key = ch;
    else if (ch >= 'A' && ch <= 'Z') { key = ch - 'A' + 'a'; shift = 1; }
    else if (ch >= '0' && ch <= '9') key = ch;
    else if (ch == '\n' || ch == '\r') key = 13;
    else if (ch == '\t') key = 9;
    else if (ch == 0x7f || ch == 0x08) key = 8;
    else if (ch == 0x1b) key = 27;
    else if (ch >= 1 && ch <= 26) { key = 'a' + ch - 1; ctrl = 1; }
    else {
        static const struct { char ch; int key; int shift; } sym[] = {
            {' ',32,0},{'-',45,0},{'=',61,0},{'[',91,0},{']',93,0},
            {'\\',92,0},{';',59,0},{'\'',39,0},{'`',96,0},{',',44,0},
            {'.',46,0},{'/',47,0},
            {'!', '1',1},{'@','2',1},{'#','3',1},{'$','4',1},{'%','5',1},
            {'^','6',1},{'&','7',1},{'*','8',1},{'(','9',1},{')','0',1},
            {'_','-',1},{'+','=',1},{'{','[',1},{'}',']',1},{'|','\\',1},
            {':',';',1},{'"','\'',1},{'~','`',1},{'<',',',1},{'>','.',1},
            {'?','/',1},
        };
        for (size_t i = 0; i < sizeof(sym)/sizeof(sym[0]); i++)
            if (sym[i].ch == ch) { key = sym[i].key; shift = sym[i].shift; break; }
    }
    if (key < 0) return frame;
    if (shift) schedule(frame, RK_SHIFT, 1);
    if (ctrl) schedule(frame, RK_CTRL, 1);
    schedule(frame, key, 1);
    schedule(frame + 8, key, 0);
    if (shift) schedule(frame + 8, RK_SHIFT, 0);
    if (ctrl) schedule(frame + 8, RK_CTRL, 0);
    return frame + 12;
}
static int type_special(int frame, int key) {
    schedule(frame, key, 1);
    schedule(frame + 8, key, 0);
    return frame + 12;
}

/* --- text screen rendering --- */
#define MAX_CELLS (80 * 50)
static unsigned char cells[MAX_CELLS * 3];
static unsigned char prev_cells[MAX_CELLS * 3];
static int prev_cols, prev_rows;

static void put_utf8(FILE *out, unsigned cp) {
    if (cp < 0x80) fputc((int)cp, out);
    else if (cp < 0x800) {
        fputc(0xC0 | (cp >> 6), out); fputc(0x80 | (cp & 0x3F), out);
    } else {
        fputc(0xE0 | (cp >> 12), out);
        fputc(0x80 | ((cp >> 6) & 0x3F), out);
        fputc(0x80 | (cp & 0x3F), out);
    }
}
static void render(FILE *out, int cols, int rows, int plain) {
    if (!plain) fputs("\033[H", out);
    for (int y = 0; y < rows; y++) {
        int last = cols - 1;
        if (plain) {
            while (last > 0) {
                unsigned ank = cells[(y * cols + last) * 3];
                if (ank != 0x20 && ank != 0) break;
                last--;
            }
        }
        for (int x = 0; x <= last; x++) {
            const unsigned char *c = &cells[(y * cols + x) * 3];
            if (plain) {
                unsigned ank = c[0], knj = c[1];
                if (knj & 0x80) fputs("  ", out);
                else if (ank >= 0x20 && ank < 0x7f) fputc(ank, out);
                else if (ank >= 0xa1 && ank <= 0xdf)
                    put_utf8(out, 0xFF61 + (ank - 0xa1));
                else fputc(ank ? '?' : ' ', out);
            } else {
                /* inline color without stray space */
                int ansi = 30 + ((c[2] & 2) ? 1 : 0) + ((c[2] & 4) ? 2 : 0)
                              + ((c[2] & 1) ? 4 : 0);
                fprintf(out, "\033[0;%d%s%sm", ansi,
                        (c[2] & 0x08) ? ";7" : "", (c[2] & 0x10) ? ";5" : "");
                unsigned ank = c[0], knj = c[1];
                if (knj & 0x80) fputs("  ", out);
                else if (ank >= 0x20 && ank < 0x7f) fputc(ank, out);
                else if (ank >= 0xa1 && ank <= 0xdf)
                    put_utf8(out, 0xFF61 + (ank - 0xa1));
                else fputc(ank ? '?' : ' ', out);
            }
        }
        if (!plain) fputs("\033[0m\033[K", out);
        if (y + 1 < rows) fputc('\n', out);
    }
    if (!plain) fputs("\033[0m", out);
    fflush(out);
}
static int screen_changed(int cols, int rows) {
    if (cols != prev_cols || rows != prev_rows) return 1;
    return memcmp(cells, prev_cells, (size_t)cols * rows * 3) != 0;
}
static void remember_screen(int cols, int rows) {
    memcpy(prev_cells, cells, (size_t)cols * rows * 3);
    prev_cols = cols; prev_rows = rows;
}

/* --- terminal raw mode --- */
static struct termios orig_termios;
static int raw_active;
static void raw_off(void) {
    if (raw_active) {
        tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios);
        fputs("\033[?25h\033[0m\n", stdout);
        raw_active = 0;
    }
}
static void raw_on(void) {
    if (tcgetattr(STDIN_FILENO, &orig_termios) != 0) return;
    struct termios t = orig_termios;
    t.c_lflag &= ~(ICANON | ECHO | ISIG);
    t.c_iflag &= ~(IXON | ICRNL);
    t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
    raw_active = 1;
    fputs("\033[2J\033[H\033[?25l", stdout);
    fflush(stdout);
}

static int swap_disk(const char *path) {
    if (!have_disk_cb) return 0;
    struct retro_game_info gi = {0};
    gi.path = path;
    disk_cb.set_eject_state(true);
    if (disk_cb.get_num_images() == 0) disk_cb.add_image_index();
    disk_cb.set_image_index(0);
    if (!disk_cb.replace_image_index(0, &gi)) return 0;
    disk_cb.set_eject_state(false);
    return 1;
}

static void usage(FILE *out) {
    fputs(
"usage: x1term [--core PATH] [--system DIR] <image>\n"
"       x1term --frames N [--keys TEXT] [--dump] <image>\n"
"  Ctrl+] quit / Ctrl+O swap disk image\n", out);
}

int main(int argc, char **argv) {
    const char *core_path = NULL;
    const char *image = NULL;
    const char *keys = NULL;
    long frames = -1;
    long keys_at = 700;
    int speed = 1;
    int dump = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--core") && i + 1 < argc) core_path = argv[++i];
        else if (!strcmp(argv[i], "--system") && i + 1 < argc) sysdir = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atol(argv[++i]);
        else if (!strcmp(argv[i], "--keys") && i + 1 < argc) keys = argv[++i];
        else if (!strcmp(argv[i], "--keys-at") && i + 1 < argc) keys_at = atol(argv[++i]);
        else if (!strcmp(argv[i], "--speed") && i + 1 < argc) speed = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--dump")) dump = 1;
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage(stdout); return 0;
        } else if (argv[i][0] != '-') image = argv[i];
        else { usage(stderr); return 2; }
    }
    if (!image) { usage(stderr); return 2; }
    if (!core_path) core_path = getenv("X1TERM_CORE");
    static char core_buf[PATH_MAX];
    if (!core_path) {
        if (access("./x1_libretro.so", R_OK) == 0) core_path = "./x1_libretro.so";
        else {
            char exe[PATH_MAX];
            ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
            if (n > 0) {
                exe[n] = 0;
                snprintf(core_buf, sizeof(core_buf), "%s/x1_libretro.so",
                         dirname(exe));
                core_path = core_buf;
            } else core_path = "./x1_libretro.so";
        }
    }
    if (load_core(core_path) != 0) return 1;
    p_retro_init();
    struct retro_game_info gi = {0};
    gi.path = image;
    if (!p_retro_load_game(&gi)) {
        fprintf(stderr, "x1term: failed to load %s\n", image);
        return 1;
    }
    int headless = frames >= 0;
    int frame = 0;
    if (keys) {
        int f = (int)keys_at; /* let TapeOS boot first */
        for (const char *p = keys; *p; p++) {
            if (p[0] == '\\' && p[1] == 'n') { f = type_char(f, '\n'); p++; }
            else if (p[0] == '\\' && p[1] == 'w') { f += 300; p++; }
            else f = type_char(f, (unsigned char)*p);
        }
    }
    if (headless) {
        for (; frame < frames; frame++) {
            apply_events(frame);
            p_retro_run();
        }
        int cols = 0, rows = 0;
        if (p_get_text(cells, MAX_CELLS, &cols, &rows) > 0 && dump)
            render(stdout, cols, rows, 1), fputc('\n', stdout);
        p_retro_unload_game();
        p_retro_deinit();
        return 0;
    }
    raw_on();
    atexit(raw_off);
    int quit = 0;
    int next_type_frame = 0;
    while (!quit) {
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        /* drain stdin */
        unsigned char buf[256];
        ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));
        for (ssize_t i = 0; n > 0 && i < n; i++) {
            unsigned char ch = buf[i];
            if (ch == 0x1d) { quit = 1; break; }        /* Ctrl+] */
            if (ch == 0x0f) {                            /* Ctrl+O */
                raw_off();
                char path[PATH_MAX];
                fputs("\ndisk image path: ", stdout); fflush(stdout);
                if (fgets(path, sizeof(path), stdin)) {
                    path[strcspn(path, "\r\n")] = 0;
                    if (*path && !swap_disk(path))
                        fprintf(stderr, "swap failed: %s\n", path);
                }
                raw_on();
                prev_cols = 0; /* force redraw */
                continue;
            }
            if (ch == 0x1b && i + 2 < n && buf[i + 1] == '[') {
                int key = -1;
                switch (buf[i + 2]) {
                case 'A': key = 273; break;
                case 'B': key = 274; break;
                case 'C': key = 275; break;
                case 'D': key = 276; break;
                case 'H': key = 278; break;
                case 'F': key = 279; break;
                }
                if (key > 0) {
                    if (next_type_frame < frame) next_type_frame = frame;
                    next_type_frame = type_special(next_type_frame, key);
                    i += 2;
                    continue;
                }
            }
            if (next_type_frame < frame) next_type_frame = frame;
            next_type_frame = type_char(next_type_frame, ch);
        }
        for (int s = 0; s < (speed > 0 ? speed : 1); s++) {
            apply_events(frame);
            p_retro_run();
            frame++;
        }
        int cols = 0, rows = 0;
        if (p_get_text(cells, MAX_CELLS, &cols, &rows) > 0 &&
            screen_changed(cols, rows)) {
            render(stdout, cols, rows, 0);
            remember_screen(cols, rows);
        }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        long elapsed_us = (t1.tv_sec - t0.tv_sec) * 1000000L
                        + (t1.tv_nsec - t0.tv_nsec) / 1000;
        long wait_us = 16667 - elapsed_us;
        if (wait_us > 0) {
            struct timespec ts = { wait_us / 1000000,
                                   (wait_us % 1000000) * 1000 };
            nanosleep(&ts, NULL);
        }
    }
    raw_off();
    p_retro_unload_game();
    p_retro_deinit();
    return 0;
}
