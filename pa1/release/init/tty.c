// init/tty.c
// terminal (tty) implementation that glues together keyboard + vga
// informal comments everywhere to explain what’s going on

#include <stdint.h>
#include <stddef.h>
#include <driver/vga.h>
#include <driver/keyboard.h>
#include "/Users/ammar/Desktop/Uni/OS_PAs/PA1/release/include/init/tty.h"


//#define TTY_DEFAULT_COLOR ((VGA_COLOR_BLUE << 4) | (VGA_COLOR_WHITE & 0x0F))

// track cursor pos and current color
static uint8_t cursor_x = 0;
static uint8_t cursor_y = 0;
static uint8_t current_color; // will set up later


// screen dimensions for text mode
#define TTY_WIDTH  80
#define TTY_HEIGHT 25

// helper: scroll screen up by one line when we hit bottom
static void scroll_if_needed(void) {
    if (cursor_y < TTY_HEIGHT) {
        return; // no need to scroll
    }

    // shift every line up one row
    vga_entry_t *buf = vga_get_screen_buffer();
    for (uint32_t y = 1; y < TTY_HEIGHT; y++) {
        for (uint32_t x = 0; x < TTY_WIDTH; x++) {
            buf[(y - 1) * TTY_WIDTH + x] = buf[y * TTY_WIDTH + x];
        }
    }

    // clear last line
    for (uint32_t x = 0; x < TTY_WIDTH; x++) {
        buf[(TTY_HEIGHT - 1) * TTY_WIDTH + x] = vga_entry(' ', current_color);
    }

    // move cursor back to last line
    cursor_y = TTY_HEIGHT - 1;
}

// initialize tty (both input + output)
void tty_init(void) {
    // set sane defaults before any prints happen
    terminal_setcolor(TTY_DEFAULT_COLOR);   // e.g., WHITE on BLACK
    terminal_move_cursor(0, 0);
    terminal_clear_scr(); 
    terminal_stdout_init();
    terminal_stdin_init();
    
}

// init stdout (vga side)
void terminal_stdout_init(void) {
    terminal_clear_scr();
    cursor_x = 0;
    cursor_y = 0;
    current_color = TTY_DEFAULT_COLOR;
    vga_move_cursor_to(cursor_x, cursor_y);
}

// init stdin (keyboard side)
void terminal_stdin_init(void) {
    
    kbd_init();
}

// clear screen and reset cursor
void terminal_clear_scr(void) {
    vga_entry_t *buf = vga_get_screen_buffer();
    for (uint32_t y = 0; y < TTY_HEIGHT; y++) {
        for (uint32_t x = 0; x < TTY_WIDTH; x++) {
            buf[y * TTY_WIDTH + x] = vga_entry(' ', current_color);
        }
    }
    cursor_x = 0;
    cursor_y = 0;
    vga_move_cursor_to(cursor_x, cursor_y);
}

// move cursor to a specific location
void terminal_move_cursor(uint8_t x, uint8_t y) {
    if (x >= TTY_WIDTH || y >= TTY_HEIGHT) return;
    cursor_x = x;
    cursor_y = y;
    vga_move_cursor_to(cursor_x, cursor_y);
}

// set color functions
void terminal_setcolor(uint8_t color) {
    current_color = color;
}

void terminal_settext_color(uint8_t color) {
    current_color = vga_entry_color(color, (current_color >> 4) & 0x0F);
}

void terminal_setbg_color(uint8_t bg) {
    // keep fg the same, update bg
    uint8_t fg = current_color & 0x0F;
    current_color = vga_entry_color(fg, bg);

    // repaint every cell in the buffer
    vga_entry_t *buf = vga_get_screen_buffer();
    for (uint32_t y = 0; y < TTY_HEIGHT; y++) {
        for (uint32_t x = 0; x < TTY_WIDTH; x++) {
            size_t i = y * TTY_WIDTH + x;
            char ch = (char)(buf[i] & 0x00FF);      // keep the character
            buf[i] = vga_entry(ch, current_color);  // reapply with new colour
        }
    }

    // leave cursor position untouched
    vga_move_cursor_to(cursor_x, cursor_y);
}


void terminal_reset_color(void) {
    current_color = TTY_DEFAULT_COLOR;
}

// put a single char on screen
void terminal_putc(char c) {
    vga_entry_t *buf = vga_get_screen_buffer();

    if (c == '\n') {
        cursor_x = 0;
        cursor_y++;
    } else if (c == '\b') {
        if (cursor_x > 0) {
            cursor_x--;
            buf[cursor_y * TTY_WIDTH + cursor_x] = vga_entry(' ', current_color);
        }
    } else {
        buf[cursor_y * TTY_WIDTH + cursor_x] = vga_entry(c, current_color);
        cursor_x++;
        if (cursor_x >= TTY_WIDTH) {
            cursor_x = 0;
            cursor_y++;
        }
    }

    scroll_if_needed();
    vga_move_cursor_to(cursor_x, cursor_y);
}

// write a buffer of chars
void terminal_write(const char* data, uint32_t size) {
    for (uint32_t i = 0; i < size; i++) {
        terminal_putc(data[i]);
    }
}

// convenience: null terminated string
void terminal_writestring(const char* data) {
    while (*data) {
        terminal_putc(*data++);
    }
}

// blocking getc from keyboard
char terminal_getc(void) {
    KBD_ENTRY e = kbd_getlastkey_buf();
    return e.ascii; // may return 0 if non-printable
}

// read a line into buffer, echo as user types
void terminal_read(char* buffer, uint32_t size) {
    uint32_t count = 0;
    while (count < size - 1) {
        KBD_ENTRY e = kbd_getlastkey_buf();
        char c = e.ascii;

        if (!c) continue; // ignore non-printables

        if (c == '\n') {
            terminal_putc('\n');
            buffer[count] = '\0';
            return;
        } else if (c == '\b') {
            if (count > 0) {
                count--;
                terminal_putc('\b'); // erase last char visually
            }
        } else {
            buffer[count++] = c;
            terminal_putc(c); // echo
        }
    }
    buffer[count] = '\0';
}

// return the current terminal color (fg+bg packed)
uint8_t terminal_get_colour(void) {
    return current_color;
}

