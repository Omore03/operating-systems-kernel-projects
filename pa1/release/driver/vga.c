// driver/vga.c
// simple VGA text-mode driver for 80x25, using 0xB8000
// comments are written casually to explain what's going on

#include <stdint.h>    // uint8_t, uint16_t, uint32_t, uintptr_t
#include <stddef.h>    // size_t
#include <driver/vga.h>
#include <utils.h>     // inb/outb helpers for port I/O

// convert (x, y) to a linear cell index in the 80x25 grid
static inline uint16_t xy_to_index(uint8_t x, uint8_t y) {
    // fits in 16 bits because max index is 80*25-1 = 1999
    return (uint16_t)((uint16_t)y * (uint16_t)VGA_WIDTH + (uint16_t)x);
}

// quick bounds check so we never write outside the 80x25 area
static inline int in_bounds(uint8_t x, uint8_t y) {
    return (x < VGA_WIDTH) && (y < VGA_HEIGHT);
}

// typed pointer to the start of the VGA text buffer (0xB8000)
// using volatile here so compiler doesn't optimize out writes
static inline volatile vga_entry_t* vga_buf(void) {
    return (volatile vga_entry_t*)(uintptr_t)VGA_ADDRESS;
}

// pack fg/bg into one color byte (bg in top 4 bits, fg in low 4 bits)
uint8_t vga_entry_color(enum vga_color fg, enum vga_color bg) {
    // mask just in case someone passes a value outside 0..15
    return (uint8_t)(((uint8_t)(bg & 0x0F) << 4) | (uint8_t)(fg & 0x0F));
}

// pack character + color into a single 16-bit cell
vga_entry_t vga_entry(unsigned char uc, uint8_t color) {
    // lower byte is ASCII char, upper byte is color attribute
    return (vga_entry_t)((vga_entry_t)uc | ((vga_entry_t)color << 8));
}

// move the VGA hardware cursor to (x, y)
void vga_move_cursor_to(uint8_t x, uint8_t y) {
    if (!in_bounds(x, y)) 
    {
        // out-of-range coords: do nothing to avoid memory/IO weirdness
        return;
    }

    // hardware cursor expects linear cell index
    const uint16_t pos = xy_to_index(x, y);

    // protocol: write register index to 0x3D4, then data byte to 0x3D5
    // low byte first
    outb((uint8_t)VGA_HARDWARE_CURSOR_CMD_SETLOW,  (uint16_t)VGA_CRTC_INDEX_PORT);
    outb((uint8_t)(pos & 0xFF),                     (uint16_t)VGA_CRTC_DATA_PORT);

    // then high byte
    outb((uint8_t)VGA_HARDWARE_CURSOR_CMD_SETHIGH, (uint16_t)VGA_CRTC_INDEX_PORT);
    outb((uint8_t)((pos >> 8) & 0xFF),              (uint16_t)VGA_CRTC_DATA_PORT);
}

// write a vga_entry_t at (x, y) in the text buffer
void vga_putentry_at(vga_entry_t entry, uint8_t x, uint8_t y) {
    if (!in_bounds(x, y)) {
        // bad coords, ignore
        return;
    }
    const uint16_t idx = xy_to_index(x, y);
    vga_buf()[idx] = entry;  // 16-bit write to the cell
}

// return a pointer to the start of the VGA text buffer (0xB8000)
// returning non-volatile here so callers can do normal ops; they can cast back if needed
vga_entry_t* vga_get_screen_buffer(void) {
    return (vga_entry_t*)(uintptr_t)VGA_ADDRESS;
}
