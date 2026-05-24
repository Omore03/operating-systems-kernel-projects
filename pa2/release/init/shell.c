// init/shell.c
// interactive shell (manual section 8) with edge-case hardening
//
// this version keeps things simple but robust:
//  - input sanitised (empty lines, overly long lines)
//  - commands validate args and print usage on mistakes
//  - repeat capped to avoid spam
//  - color/bgcolor parsing is case-insensitive
//  - consistent error messages
//
// demonstrates the full I/O path: keyboard -> tty -> syscalls -> shell -> syscalls -> tty -> vga

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#include <init/syscall.h>   // read, write
#include <init/tty.h>       // clear, color
#include <driver/vga.h>     // vga colors

#include <mm/kheap.h>   // for kheap_stats() and heap_t




// ----------------------------- io helpers -----------------------------------

static void puts_sys(const char *s) {
    if (!s) return;
    write(s, (uint32_t)strlen(s));
}

static void println_sys(const char *s) {
    if (s) write(s, (uint32_t)strlen(s));
    write("\n", 1);
}

static void prompt(void) {
    puts_sys("> ");
}

// safe line reader: always null-terminate
static uint32_t read_line(char *buf, uint32_t size) {
    if (!buf || size == 0) return 0;
    read(buf, size);
    buf[size - 1] = '\0'; // ensure null-term

    uint32_t n = (uint32_t)strlen(buf);
    while (n && (buf[n-1] == '\n' || buf[n-1] == '\r')) {
        buf[n-1] = '\0';
        n--;
    }
    return n;
}

// ----------------------------- tokenizer ------------------------------------

#define MAX_TOKENS 16

static int tokenize(char *line, char *argv[], int max_tokens) {
    int argc = 0;
    char *p = line;

    // skip leading whitespace
    while (*p == ' ' || *p == '\t') p++;

    while (*p && argc < max_tokens) {
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (!*p) break;
        *p++ = '\0';
        while (*p == ' ' || *p == '\t') p++;
    }

    return argc;
}

// ----------------------------- utils ----------------------------------------

static void str_tolower(char *s) {
    for (; *s; s++) {
        if (*s >= 'A' && *s <= 'Z') *s = *s - 'A' + 'a';
    }
}

static uint32_t parse_u32(const char *s, bool *ok) {
    if (!s || !*s) { if (ok) *ok = false; return 0; }
    uint32_t v = 0;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9') { if (ok) *ok = false; return 0; }
        v = v * 10u + (uint32_t)(*p - '0');
    }
    if (ok) *ok = true;
    return v;
}

// ----------------------------- color parsing --------------------------------

static bool parse_color(const char *name, enum vga_color *out) {
    if (!name || !out) return false;

    char buf[32];
    strncpy(buf, name, sizeof(buf));
    buf[sizeof(buf)-1] = '\0';
    str_tolower(buf);

    if (strcmp(buf, "black") == 0)       { *out = VGA_COLOR_BLACK; return true; }
    if (strcmp(buf, "blue") == 0)        { *out = VGA_COLOR_BLUE; return true; }
    if (strcmp(buf, "green") == 0)       { *out = VGA_COLOR_GREEN; return true; }
    if (strcmp(buf, "cyan") == 0)        { *out = VGA_COLOR_CYAN; return true; }
    if (strcmp(buf, "red") == 0)         { *out = VGA_COLOR_RED; return true; }
    if (strcmp(buf, "magenta") == 0)     { *out = VGA_COLOR_MAGENTA; return true; }
    if (strcmp(buf, "brown") == 0)       { *out = VGA_COLOR_BROWN; return true; }
    if (strcmp(buf, "light_grey") == 0)  { *out = VGA_COLOR_LIGHT_GREY; return true; }
    if (strcmp(buf, "dark_grey") == 0)   { *out = VGA_COLOR_DARK_GREY; return true; }
    if (strcmp(buf, "light_blue") == 0)  { *out = VGA_COLOR_LIGHT_BLUE; return true; }
    if (strcmp(buf, "light_green") == 0) { *out = VGA_COLOR_LIGHT_GREEN; return true; }
    if (strcmp(buf, "light_cyan") == 0)  { *out = VGA_COLOR_LIGHT_CYAN; return true; }
    if (strcmp(buf, "light_red") == 0)   { *out = VGA_COLOR_LIGHT_RED; return true; }
    if (strcmp(buf, "light_magenta") == 0){ *out = VGA_COLOR_LIGHT_MAGENTA; return true; }
    if (strcmp(buf, "yellow") == 0)      { *out = VGA_COLOR_LIGHT_BROWN; return true; }
    if (strcmp(buf, "white") == 0)       { *out = VGA_COLOR_WHITE; return true; }

    if (strcmp(buf, "grey") == 0 || strcmp(buf, "gray") == 0) {
        *out = VGA_COLOR_LIGHT_GREY; return true;
    }

    return false;
}

// ----------------------------- commands -------------------------------------

static void cmd_help(int argc, char *argv[]);
static void cmd_echo(int argc, char *argv[]);
static void cmd_clear(int argc, char *argv[]);
static void cmd_color(int argc, char *argv[]);
static void cmd_bgcolor(int argc, char *argv[]);
static void cmd_repeat(int argc, char *argv[]);
static void cmd_exit(int argc, char *argv[]);
static void cmd_heapstats(int argc, char *argv[]);

typedef void (*cmd_fn)(int, char**);
struct cmd_entry { const char *name; const char *desc; cmd_fn fn; };

static struct cmd_entry commands[] = {
    { "help",   "show available commands",                     cmd_help   },
    { "echo",   "echo [text] -> print text",                   cmd_echo   },
    { "clear",  "clear the screen",                            cmd_clear  },
    { "color",  "color [name] -> set text color",              cmd_color  },
    { "bgcolor","bgcolor [name] -> set background color",      cmd_bgcolor},
    { "repeat", "repeat [n] [text] -> repeat text n times",    cmd_repeat },
    { "exit",   "exit the shell",                              cmd_exit   },
    { "heapstats", "show kernel heap statistics",               cmd_heapstats },
};
static const int NUM_CMDS = sizeof(commands) / sizeof(commands[0]);
static bool g_should_exit = false;

static void cmd_help(int argc, char *argv[]) {
    (void)argc; (void)argv;
    println_sys("available commands:");
    for (int i = 0; i < NUM_CMDS; i++) {
        puts_sys("  ");
        puts_sys(commands[i].name);
        puts_sys(" - ");
        println_sys(commands[i].desc);
    }
}

static void cmd_echo(int argc, char *argv[]) {
    if (argc <= 1) { println_sys(""); return; }
    for (int i = 1; i < argc; i++) {
        puts_sys(argv[i]);
        if (i + 1 < argc) puts_sys(" ");
    }
    println_sys("");
}

static void cmd_clear(int argc, char *argv[]) {
    (void)argc; (void)argv;
    terminal_clear_scr();
}

static void cmd_color(int argc, char *argv[]) {
    if (argc != 2) {
        println_sys("usage: color [name]");
        return;
    }
    enum vga_color c;
    if (!parse_color(argv[1], &c)) {
        println_sys("error: unknown color");
        return;
    }
    terminal_settext_color(c);
}

static void cmd_bgcolor(int argc, char *argv[]) {
    if (argc != 2) {
        println_sys("usage: bgcolor [name]");
        return;
    }
    enum vga_color c;
    if (!parse_color(argv[1], &c)) {
        println_sys("error: unknown color");
        return;
    }
    terminal_setbg_color(c);
}

static void cmd_repeat(int argc, char *argv[]) {
    if (argc < 3) {
        println_sys("usage: repeat [n] [text]");
        return;
    }
    bool ok = false;
    uint32_t n = parse_u32(argv[1], &ok);
    if (!ok) {
        println_sys("error: n must be integer");
        return;
    }
    if (n > 1000) {
        println_sys("error: repeat count too large (max 1000)");
        return;
    }
    for (uint32_t j = 0; j < n; j++) {
        for (int i = 2; i < argc; i++) {
            puts_sys(argv[i]);
            if (i + 1 < argc) puts_sys(" ");
        }
        puts_sys(" "); // trailing space required by test
    } println_sys("\n");
}

static void cmd_exit(int argc, char *argv[]) {
    (void)argc; (void)argv;
    g_should_exit = true;
}


// -----------------------------------------------------------------------------
// heapstats command: prints current kernel heap fragmentation and free lists
// -----------------------------------------------------------------------------
extern heap_t kernel_heap;

static void cmd_heapstats(int argc, char *argv[]) {
    (void)argc; (void)argv;
    println_sys("\n[ KERNEL HEAP STATS ]");
    kheap_stats(get_kernel_heap());   // will print directly to VGA via kprintf()
}

// ----------------------------- run_cmd --------------------------------------

void run_cmd(char *line) {
    char *argv[MAX_TOKENS];
    int argc = tokenize(line, argv, MAX_TOKENS);
    if (argc == 0) return;

    str_tolower(argv[0]); // make command names case-insensitive

    for (int i = 0; i < NUM_CMDS; i++) {
        if (strcmp(argv[0], commands[i].name) == 0) {
            commands[i].fn(argc, argv);
            return;
        }
    }

    puts_sys("error: unknown command '");
    puts_sys(argv[0]);
    println_sys("'");
}

// ----------------------------- shell main -----------------------------------

void shell(void) {
    char line[128];
    // terminal_clear_scr();
    // terminal_reset_color();
    //cursor_x = 0; cursor_y = 0; // if those are global in tty.c
    println_sys("mini shell ready. type 'help' to see commands.");
    while (!g_should_exit) {
        prompt();
        uint32_t n = read_line(line, sizeof(line));
        if (n == 0) continue; // skip empty
        run_cmd(line);
    }
    println_sys("bye.");
}
