/*
 * Copyright 2026 Rafael Peixoto
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this
 * software and associated documentation files (the "Software"), to deal in the Software
 * without restriction, including without limitation the rights to use, copy, modify,
 * merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
 * PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
 * HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
 * OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

/* RafaTERM: an 80x25 CP437/ASCII terminal. C99 + SDL2. */
#define _DEFAULT_SOURCE // Dear Coder/programmer: Please do not delete this, thank you
#define _NETBSD_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#if defined(__linux__)
#include <pty.h>
#elif defined(__FreeBSD__) || defined(__DragonFly__)
#include <libutil.h>
#else
#include <util.h>
#endif
#include <SDL.h>
#include "font.h"

#define COLS 80
#define ROWS 25
// Context: IBM/DOS used 9x16 even it 8x16 so it can have crisp (crisp like crispy doom?)
// 1 Pixel spacing between characters
#define WIDTH (COLS * 9)
#define HEIGHT (ROWS * 16)

typedef struct { unsigned char ch, fg, bg; } Cell;

/* VGA colors in ANSI order */
// AKA, IBM Colors, DOS Colors, BBS Colors, now imagine 
// if it was PLAYPAL lump colors in RafaTERM
// Well, i never seen 256 colors program in terminal 
// so i think it would waste of CPU trying to put 256 Colors
static const uint32_t palette[16] = {
    0xFF000000, 0xFFAA0000, 0xFF00AA00, 0xFFAA5500,
    0xFF0000AA, 0xFFAA00AA, 0xFF00AAAA, 0xFFAAAAAA,
    0xFF555555, 0xFFFF5555, 0xFF55FF55, 0xFFFFFF55,
    0xFF5555FF, 0xFFFF55FF, 0xFF55FFFF, 0xFFFFFFFF
};

static Cell screen[ROWS][COLS];
static uint32_t pixels[WIDTH * HEIGHT];
static int cx, cy;
static int fg = 7, bg = 0, bold, reverse, invisible, altchars;
static enum { NORMAL, ESC, CSI, CHARSET, OSC, OSC_ESC } state;
static int params[16], nparams, private_seq;
static unsigned char last_char = ' ';
/* one save slot, shared by ESC 7 / ESC 8 and CSI s / CSI u */
static struct {
    int cx, cy, fg, bg, bold, reverse, invisible, altchars;
} saved = { 0, 0, 7, 0, 0, 0, 0, 0 };
static int pty = -1;
/* selected cells, counted from the top left; -1 means no selection */
static int sel_start = -1, sel_end = -1, selecting;

static void send_bytes(const char *s, size_t n)
{
    while (n > 0) {
        ssize_t w = write(pty, s, n);
        if (w > 0) { s += w; n -= (size_t)w; }
        else if (w < 0 && (errno == EAGAIN || errno == EINTR)) SDL_Delay(1);
        else return;
    }
}

static void send_str(const char *s) { send_bytes(s, strlen(s)); }

static Cell blank(void)
{
    Cell c = { ' ', 7, 0 };
    c.bg = (unsigned char)bg;
    return c;
}

/* clear cells [from, to) counted from the top left */
static void clear_range(int from, int to)
{
    for (int i = from; i < to; i++)
        screen[i / COLS][i % COLS] = blank();
}

/* positive n moves rows [top, ROWS) up, negative moves them down */
static void scroll(int top, int n)
{
    int height = ROWS - top;
    int count = abs(n) < height ? abs(n) : height;
    size_t bytes = (size_t)(height - count) * sizeof screen[0];

    if (n > 0) {
        memmove(screen[top], screen[top + count], bytes);
        clear_range((ROWS - count) * COLS, ROWS * COLS);
    } else {
        memmove(screen[top + count], screen[top], bytes);
        clear_range(top * COLS, (top + count) * COLS);
    }
}

static void newline(void)
{
    if (cy == ROWS - 1) scroll(0, 1);
    else cy++;
}

static void put_char(unsigned char ch)
{
    int f = (bold && fg < 8) ? fg + 8 : fg;
    int b = bg;
    if (reverse) { int t = f; f = b; b = t; }
    if (invisible) f = b;

    screen[cy][cx].ch = ch;
    screen[cy][cx].fg = (unsigned char)f;
    screen[cy][cx].bg = (unsigned char)b;
    last_char = ch;

    /* wrap at once: the "ansi" terminfo entry has am without xenl */
    if (++cx == COLS) { cx = 0; newline(); }
}

static void sgr(void)
{
    for (int i = 0; i < nparams; i++) {
        int p = params[i];
        if (p == 0) { fg = 7; bg = 0; bold = reverse = invisible = 0; }
        else if (p == 1) bold = 1;
        else if (p == 7) reverse = 1;
        else if (p == 8) invisible = 1;
        else if (p == 10) altchars = 0;
        else if (p == 11) altchars = 1;
        else if (p == 22) bold = 0;
        else if (p == 27) reverse = 0;
        else if (p >= 30 && p <= 37) fg = p - 30;
        else if (p == 39) fg = 7;
        else if (p >= 40 && p <= 47) bg = p - 40;
        else if (p == 49) bg = 0;
        else if (p >= 90 && p <= 97) fg = p - 90 + 8;
        else if (p >= 100 && p <= 107) bg = p - 100 + 8;
        /* SGR 0 also resets the charset */
        if (p == 0) altchars = 0;
    }
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void save_cursor(void)
{
    saved.cx = cx;
    saved.cy = cy;
    saved.fg = fg;
    saved.bg = bg;
    saved.bold = bold;
    saved.reverse = reverse;
    saved.invisible = invisible;
    saved.altchars = altchars;
}

/* ESC 8 restores the colors too, CSI u only the position */
static void restore_cursor(int attributes)
{
    cx = saved.cx;
    cy = saved.cy;
    if (!attributes) return;
    fg = saved.fg;
    bg = saved.bg;
    bold = saved.bold;
    reverse = saved.reverse;
    invisible = saved.invisible;
    altchars = saved.altchars;
}

static void csi(unsigned char final)
{
    int p = params[0], n = p ? p : 1;
    int here = cy * COLS + cx, rest = COLS - cx;
    int m = n < rest ? n : rest;
    char reply[32];

    if (private_seq) return;

    switch (final) {
    case 'A': cy -= n; break;
    case 'B': cy += n; break;
    case 'C': cx += n; break;
    case 'D': cx -= n; break;
    case 'G': cx = n - 1; break;
    case 'd': cy = n - 1; break;
    case 'H': case 'f':
        cy = n - 1;
        cx = (nparams > 1 && params[1]) ? params[1] - 1 : 0;
        break;
    case 'I': cx = (cx / 8 + n) * 8; break;
    case 'Z': cx = ((cx + 7) / 8 - n) * 8; break;
    case 'J':
        if (p == 0) clear_range(here, ROWS * COLS);
        else if (p == 1) clear_range(0, here + 1);
        else clear_range(0, ROWS * COLS);
        break;
    case 'K':
        if (p == 0) clear_range(here, here + rest);
        else if (p == 1) clear_range(cy * COLS, here + 1);
        else clear_range(cy * COLS, (cy + 1) * COLS);
        break;
    case 'X': clear_range(here, here + m); break;
    case 'P':
        memmove(&screen[cy][cx], &screen[cy][cx + m], (size_t)(rest - m) * sizeof(Cell));
        clear_range((cy + 1) * COLS - m, (cy + 1) * COLS);
        break;
    case '@':
        memmove(&screen[cy][cx + m], &screen[cy][cx], (size_t)(rest - m) * sizeof(Cell));
        clear_range(here, here + m);
        break;
    case 'L': scroll(cy, -n); break;
    case 'M': scroll(cy, n); break;
    case 'S': scroll(0, n); break;
    case 'T': scroll(0, -n); break;
    case 'b':
        for (int i = 0; i < n && i < COLS * ROWS; i++) put_char(last_char);
        break;
    case 'm': sgr(); break;
    case 's': save_cursor(); break;
    case 'u': restore_cursor(0); break;
    case 'n':
        if (p == 6) {
            snprintf(reply, sizeof reply, "\033[%d;%dR", cy + 1, cx + 1);
            send_str(reply);
        }
        break;
    case 'c': send_str("\033[?1;0c"); break;
    }

    cx = clamp(cx, 0, COLS - 1);
    cy = clamp(cy, 0, ROWS - 1);
}

static void feed(unsigned char c)
{
    switch (state) {
    case NORMAL:
        if (c == 27) state = ESC;
        else if (c == '\r') cx = 0;
        else if (c == '\n' || c == 11 || c == 12) newline();
        else if (c == '\b') { /* goes back up a wrapped line, for sh */
            if (cx > 0) cx--;
            else if (cy > 0) { cx = COLS - 1; cy--; }
        }
        else if (c == '\t') cx = clamp((cx / 8 + 1) * 8, 0, COLS - 1);
        else if (c == 0 || c == 7) break;
        else if (c >= 32 || altchars) put_char(c);
        break;
    case ESC:
        state = NORMAL;
        if (c == '[') {
            state = CSI;
            memset(params, 0, sizeof params);
            nparams = 1;
            private_seq = 0;
        } else if (c == ']') state = OSC;
        else if (c == '7') save_cursor();
        else if (c == '8') restore_cursor(1);
        else if (c == '(' || c == ')' || c == '*' || c == '+') state = CHARSET;
        break;
    case CSI:
        if (c >= '0' && c <= '9') {
            int *p = &params[nparams - 1];
            if (*p < 10000) *p = *p * 10 + (c - '0');
        } else if (c == ';') {
            if (nparams < 16) nparams++;
        } else if (c >= '<' && c <= '?') private_seq = 1;
        else if (c >= 0x40 && c <= 0x7E) { state = NORMAL; csi(c); }
        else if (c == 24 || c == 26) state = NORMAL;
        break;
    case CHARSET:
        state = NORMAL;
        break;
    case OSC:
        if (c == 7) state = NORMAL;
        else if (c == 27) state = OSC_ESC;
        break;
    case OSC_ESC:
        state = NORMAL;
        break;
    }
}

static void draw_glyph(int x, int y, unsigned char c, uint32_t f, uint32_t b)
{
    for (int row = 0; row < 16; row++) {
        unsigned char bits = cp437_8x16_bin[c * 16 + row];
        uint32_t *out = pixels + (y * 16 + row) * WIDTH + x * 9;

        for (int col = 0; col < 8; col++)
            out[col] = (bits & (0x80 >> col)) ? f : b;
        /* Line Graphics Enable */
        out[8] = (c >= 0xC0 && c <= 0xDF && (bits & 1)) ? f : b;
    }
}

static int selected(int i)
{
    int lo = sel_start < sel_end ? sel_start : sel_end;
    int hi = sel_start < sel_end ? sel_end : sel_start;
    return sel_start >= 0 && i >= lo && i <= hi;
}

static void render(SDL_Renderer *ren, SDL_Texture *tex, int cursor_on)
{
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) {
            Cell c = screen[y][x];
            if (selected(y * COLS + x))
                draw_glyph(x, y, c.ch, palette[0], palette[7]);
            else
                draw_glyph(x, y, c.ch, palette[c.fg], palette[c.bg]);
        }

    if (cursor_on) /* underline cursor, like DOS */
        for (int row = 14; row < 16; row++)
            for (int col = 0; col < 9; col++)
                pixels[(cy * 16 + row) * WIDTH + cx * 9 + col] = palette[7];

    SDL_UpdateTexture(tex, NULL, pixels, WIDTH * sizeof(uint32_t));
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, NULL, NULL);
    SDL_RenderPresent(ren);
}

static int cell_at(int px, int py)
{
    return clamp(py / 16, 0, ROWS - 1) * COLS + clamp(px / 9, 0, COLS - 1);
}

static void copy_selection(void)
{
    char text[ROWS * (COLS + 1) + 1];
    int len = 0, line_end = 0, row = -1;

    if (sel_start < 0) return;

    for (int i = 0; i < ROWS * COLS; i++) {
        if (!selected(i)) continue;
        if (row >= 0 && i / COLS != row) {
            len = line_end; /* drop trailing spaces */
            text[len++] = '\n';
            line_end = len;
        }
        row = i / COLS;

        unsigned char c = screen[row][i % COLS].ch;
        text[len++] = (c >= 32 && c < 127) ? (char)c : '?';
        if (c != ' ') line_end = len;
    }
    text[line_end] = '\0';
    SDL_SetClipboardText(text);
}

static void paste(void)
{
    char *text = SDL_GetClipboardText();
    if (!text) return;

    for (const char *s = text; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '\n') send_str("\r");
        else if (c == '\t' || (c >= 32 && c < 127)) send_bytes(s, 1);
    }
    SDL_free(text);
}

// SCREENSHOTS.
// This will use PCX.

static void put_le16(unsigned char *p, int v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)(v >> 8);
}

/* turn a pixel back into its palette index */
static unsigned char color_index(uint32_t pixel)
{
    for (int i = 0; i < 16; i++)
        if (palette[i] == pixel) return (unsigned char)i;
    return 0;
}

static void write_pcx(FILE *f)
{
    unsigned char head[128] = { 0 };

    head[0] = 0x0A;               /* PCX id */
    head[1] = 5;                  /* version 3.0 */
    head[2] = 1;                  /* RLE */
    head[3] = 8;                  /* bits per pixel */
    put_le16(head + 8, WIDTH - 1);   /* xmax, xmin and ymin are 0 */
    put_le16(head + 10, HEIGHT - 1); /* ymax */
    put_le16(head + 12, WIDTH);
    put_le16(head + 14, HEIGHT);
    head[65] = 1;                 /* one color plane */
    put_le16(head + 66, WIDTH);   /* bytes per line, must be even */
    put_le16(head + 68, 1);       /* color palette */
    fwrite(head, 1, sizeof head, f);

    for (int y = 0; y < HEIGHT; y++) {
        const uint32_t *row = pixels + y * WIDTH;

        /* runs never cross a scanline and hold at most 63 pixels */
        for (int x = 0, run; x < WIDTH; x += run) {
            for (run = 1; run < 63 && x + run < WIDTH; run++)
                if (row[x + run] != row[x]) break;

            unsigned char index = color_index(row[x]);
            if (run > 1 || index >= 0xC0) fputc(0xC0 | run, f);
            fputc(index, f);
        }
    }

    /* 256 color palette at the end: we only use the first 16 */
    fputc(0x0C, f);
    for (int i = 0; i < 256; i++) {
        uint32_t c = i < 16 ? palette[i] : 0;
        fputc((int)((c >> 16) & 0xFF), f);
        fputc((int)((c >> 8) & 0xFF), f);
        fputc((int)(c & 0xFF), f);
    }
}

/* save the window as the first free RAFA00.PCX to RAFA99.PCX */
static void screenshot(void)
{
    // Sou um egocentrico do caralho e dou o meu próprio nome a alguns dos meus projetos
    // Primeiro foi RPONG, RafaTERM e agora as images no RafaTERM
    // Foda-se
    char name[] = "RAFA00.PCX";

    for (int i = 0; i < 100; i++) {
        name[4] = (char)('0' + i / 10);
        name[5] = (char)('0' + i % 10);

        /* O_EXCL never overwrites an existing file */
        int fd = open(name, O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            break;
        }
        FILE *f = fdopen(fd, "wb");
        if (!f) { close(fd); break; }
        write_pcx(f);
        int failed = ferror(f);
        if (fclose(f) != 0 || failed) break;
        fprintf(stderr, "screenshot: %s\n", name);
        return;
    }
    fprintf(stderr, "screenshot: could not save %s\n", name);
}

static SDL_Window *window;

static void set_scale(int scale)
{
    SDL_RestoreWindow(window); /* a maximized window keeps its size */
    SDL_SetWindowSize(window, WIDTH * scale, HEIGHT * scale);
}

static void key_down(SDL_Keysym k)
{
    static const struct { SDL_Keycode key; const char *seq; } keys[] = {
        { SDLK_RETURN, "\r" },       { SDLK_KP_ENTER, "\r" },
        { SDLK_BACKSPACE, "\b" },    { SDLK_ESCAPE, "\033" },
        { SDLK_UP, "\033[A" },       { SDLK_DOWN, "\033[B" },
        { SDLK_RIGHT, "\033[C" },    { SDLK_LEFT, "\033[D" },
        { SDLK_HOME, "\033[H" },     { SDLK_END, "\033[F" },
        { SDLK_INSERT, "\033[L" },   { SDLK_DELETE, "\033[3~" },
        { SDLK_PAGEUP, "\033[5~" },  { SDLK_PAGEDOWN, "\033[6~" }
    };

    /* must come before the Ctrl handling, or Ctrl+Shift+C sends ^C */
    // Or it will send you SIGINT

    if ((k.mod & KMOD_CTRL) && (k.mod & KMOD_SHIFT)) {
        if (k.sym == SDLK_c) { copy_selection(); return; }
        if (k.sym == SDLK_v) { paste(); return; }
        // Screenshot key
        if (k.sym == SDLK_s) { screenshot(); return; }
        if (k.sym == SDLK_1) { set_scale(1); return; }
        if (k.sym == SDLK_2) { set_scale(2); return; }
    }
    if (k.sym == SDLK_TAB) {
        send_str((k.mod & KMOD_SHIFT) ? "\033[Z" : "\t");
        return;
    }
    if ((k.mod & KMOD_CTRL) && !(k.mod & KMOD_ALT)) {
        if ((k.sym >= 'a' && k.sym <= 'z') || k.sym == '[' ||
            k.sym == '\\' || k.sym == ']' || k.sym == ' ') {
            char c = (char)(k.sym & 0x1F);
            send_bytes(&c, 1);
            return;
        }
    }
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++)
        if (keys[i].key == k.sym) { send_str(keys[i].seq); return; }
}

static pid_t spawn_shell(void)
{
    struct winsize ws = { ROWS, COLS, WIDTH, HEIGHT };
    pid_t pid = forkpty(&pty, NULL, NULL, &ws);
    
    // This is where Terminal builds Pandemonium
    // like in Paradise Lost.
    // Or DIS if you want Spider Mastermind.

    if (pid == 0) {
        struct termios t;
        if (tcgetattr(STDIN_FILENO, &t) == 0) {
            t.c_cc[VERASE] = '\b';
            tcsetattr(STDIN_FILENO, TCSANOW, &t);
        }
        setenv("LC_ALL", "C", 1);
        setenv("LANG", "C", 1);
        setenv("TERM", "ansi", 1);
        unsetenv("COLUMNS");
        unsetenv("LINES");
        unsetenv("COLORTERM");
        /* exec only returns if it fails, so sh is the fallback */
        execlp("mksh", "mksh", (char *)NULL);
        execl("/bin/sh", "sh", (char *)NULL);
        perror("execl");
        _exit(127);
    }
    return pid;
}

/* returns 0 once the shell is gone */
static int read_pty(void)
{
    unsigned char buf[4096];

    for (int round = 0; round < 16; round++) {
        ssize_t n = read(pty, buf, sizeof buf);
        if (n > 0 && !selecting)
            sel_start = -1; /* the text under the selection may change */
        if (n > 0)
            for (ssize_t i = 0; i < n; i++) feed(buf[i]);
        else
            return n < 0 && (errno == EAGAIN || errno == EINTR);
    }
    return 1;
}

int main(void)
{
    clear_range(0, ROWS * COLS);

    if (spawn_shell() < 0) { perror("forkpty"); return 1; }
    fcntl(pty, F_SETFL, fcntl(pty, F_GETFL) | O_NONBLOCK);

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    // This is actual Window that SDL2 creates after Shell Checker.
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0"); /* point sampling */
    SDL_Window *win = SDL_CreateWindow("RafaTERM", SDL_WINDOWPOS_CENTERED,
                                       SDL_WINDOWPOS_CENTERED, WIDTH, HEIGHT,
                                       SDL_WINDOW_RESIZABLE);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, 0) : NULL;
    if (ren) {
        /* whole-number scaling only, with black borders around it */
        SDL_RenderSetLogicalSize(ren, WIDTH, HEIGHT);
        SDL_RenderSetIntegerScale(ren, SDL_TRUE);
        SDL_SetWindowMinimumSize(win, WIDTH, HEIGHT);
        window = win;
    }
    SDL_Texture *tex = ren ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
        SDL_TEXTUREACCESS_STREAMING, WIDTH, HEIGHT) : NULL;
    if (!tex) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_StartTextInput();

    int running = 1;
    while (running) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 10)) {
            do {
                if (e.type == SDL_QUIT) running = 0;
                else if (e.type == SDL_KEYDOWN) key_down(e.key.keysym);
                else if (e.type == SDL_MOUSEBUTTONDOWN &&
                         e.button.button == SDL_BUTTON_LEFT) {
                    selecting = 1;
                    sel_start = -1;
                    sel_end = cell_at(e.button.x, e.button.y);
                } else if (e.type == SDL_MOUSEMOTION && selecting) {
                    int i = cell_at(e.motion.x, e.motion.y);
                    /* a plain click selects nothing */
                    if (sel_start < 0 && i != sel_end) sel_start = sel_end;
                    sel_end = i;
                } else if (e.type == SDL_MOUSEBUTTONUP &&
                           e.button.button == SDL_BUTTON_LEFT) {
                    selecting = 0;
                }
                else if (e.type == SDL_TEXTINPUT) {
                    /* ASCII only: drop the UTF-8 bytes SDL may give us */
                    for (const char *s = e.text.text; *s; s++)
                        if ((unsigned char)*s < 0x80) send_bytes(s, 1);
                }
            } while (SDL_PollEvent(&e));
        }
        if (!read_pty()) running = 0;
        render(ren, tex, (SDL_GetTicks() / 500) % 2 == 0);
    }
    
    // These API name sound
    // Something you would see
    // in Deathcore Video
    // SDL should do
    // SDL_RipAndTearTexture
    // Next update
    // I sound dad making dad joke
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    close(pty);
    return 0;
}