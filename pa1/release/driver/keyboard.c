#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include <driver/keyboard.h>
#include <utils.h>
#include <interrupts.h>

// forward declaration of our irq handler
void kbd_interrupt_handler(interrupt_context_t *ctx);


//! a ring buffer to store input characters 
#define KBD_RING_BUF_SIZE 32

//! private data


static KBD_ENTRY _kbd_ring_buffer[KBD_RING_BUF_SIZE];	// this buffer only stores the valid keycodes
static uint32_t  _kbd_ring_buffer_head = 0; // head of the ring buffer
static uint32_t  _kbd_ring_buffer_tail = 0; // tail of the ring buffer

// modifier and toggle state
static bool shift_down   = false;
static bool ctrl_down    = false;
static bool alt_down     = false;
static bool caps_on      = false;
static bool num_on       = false;
static bool scroll_on    = false;

//! private functions for ring buffer management
static bool 	 _kbd_ring_buffer_full(void);
static bool 	 _kbd_ring_buffer_empty(void);
static void 	 _kbd_ring_buffer_push(KBD_KEYCODE key);
static KBD_ENTRY _kbd_ring_buffer_pop(void);

//! standard keyboard scancode set. array index represents the make code
static const KBD_KEYCODE _kbd_scancode_set[] = {
	KEY_UNKNOWN, KEY_ESCAPE,									// 0x00 - 0x01
	KEY_1, KEY_2, KEY_3, KEY_4, KEY_5,							// 0x02 - 0x06
	KEY_6, KEY_7, KEY_8, KEY_9, KEY_0,							// 0x07 - 0x0b
	KEY_MINUS, KEY_EQUAL, KEY_BACKSPACE, KEY_TAB,				// 0x0c - 0x0f
	KEY_Q, KEY_W, KEY_E, KEY_R, KEY_T,							// 0x10 - 0x14
	KEY_Y, KEY_U, KEY_I, KEY_O, KEY_P,							// 0x15 - 0x19
	KEY_LEFTBRACKET, KEY_RIGHTBRACKET, KEY_RETURN, KEY_LCTRL,   // 0x1a - 0x1d
	KEY_A, KEY_S, KEY_D, KEY_F, KEY_G,							// 0x1e - 0x22
	KEY_H, KEY_J, KEY_K, KEY_L, KEY_SEMICOLON,					// 0x23 - 0x27
	KEY_QUOTE, KEY_GRAVE, KEY_LSHIFT, KEY_BACKSLASH, 			// 0x28 - 0x2b
	KEY_Z, KEY_X, KEY_C, KEY_V, KEY_B, KEY_N, KEY_M,			// 0x2c - 0x32
	KEY_COMMA, KEY_DOT, KEY_SLASH, KEY_RSHIFT,					// 0x33 - 0x36
	KEY_KP_ASTERISK, KEY_RALT, KEY_SPACE, KEY_CAPSLOCK,			// 0x37 - 0x3a
	KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, 					// 0x3b - 0x3f
	KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10,					// 0x40 - 0x44
	KEY_KP_NUMLOCK, KEY_SCROLLLOCK, KEY_HOME,					// 0x45 - 0x47
	KEY_KP_8, KEY_PAGEUP,										// 0x48 - 0x49
	KEY_KP_2, KEY_KP_3, KEY_KP_0, KEY_KP_DECIMAL,				// 0x50 - 0x53
	KEY_UNKNOWN, KEY_UNKNOWN, KEY_UNKNOWN, 						// 0x54 - 0x56
	KEY_F11, KEY_F12											// 0x57 - 0x58
};

#define KBD_SCANCODE_BREAK 0x80 // break code offset

//! check if the keyboard ring buffer is full
bool _kbd_ring_buffer_full (void) {
	return ((_kbd_ring_buffer_head + 1) % KBD_RING_BUF_SIZE) == _kbd_ring_buffer_tail;
}
//! check if the keyboard ring buffer is empty
bool _kbd_ring_buffer_empty (void) {
	return _kbd_ring_buffer_head == _kbd_ring_buffer_tail;
}

//! push a key to the keyboard ring buffer, to be retrieved by higher level functions
void _kbd_ring_buffer_push(KBD_KEYCODE key) {
	if (_kbd_ring_buffer_full()) {
		// if full we just drop the new key, simple and safe
		return;
	}
	_kbd_ring_buffer[_kbd_ring_buffer_head].keycode = key; // push the key to the buffer
	_kbd_ring_buffer[_kbd_ring_buffer_head].ascii   = kbd_keycode_to_ascii(key); // store ascii translation
	_kbd_ring_buffer_head = (_kbd_ring_buffer_head + 1) % KBD_RING_BUF_SIZE; // update head
}

//! pop a key from the keyboard ring buffer, to be retrieved by higher level functions
KBD_ENTRY _kbd_ring_buffer_pop (void) {
	if (_kbd_ring_buffer_empty()) {
		// buffer is empty, return dummy
		return (KBD_ENTRY) {.keycode=KEY_UNKNOWN, .ascii='\0'};
	}
	KBD_ENTRY key = _kbd_ring_buffer[_kbd_ring_buffer_tail]; // pop the key from the buffer
	_kbd_ring_buffer_tail = (_kbd_ring_buffer_tail + 1) % KBD_RING_BUF_SIZE; // update tail
	return key;
}

//! initialize the keyboard driver
void kbd_init(void) {
	// reset ring buffer
	_kbd_ring_buffer_head = 0;
	_kbd_ring_buffer_tail = 0;

	// reset modifier and toggle states
	shift_down = ctrl_down = alt_down = false;
	caps_on = num_on = scroll_on = false;

	// register the irq1 handler
	register_interrupt_handler(IRQ1_KEYBOARD, kbd_interrupt_handler);
}

//! main keyboard interrupt handler, gets called on irq1
void kbd_interrupt_handler(interrupt_context_t *ctx) {
	// read raw scancode
	uint8_t scancode = inb(KBD_ENC_INPUT_BUF);

	// check make/break
	bool is_break = scancode & KBD_SCANCODE_BREAK;
	uint8_t code = scancode & ~KBD_SCANCODE_BREAK;

	// make sure scancode is in table
	if (code >= sizeof(_kbd_scancode_set)/sizeof(_kbd_scancode_set[0])) {
		return; // ignore invalid
	}

	KBD_KEYCODE key = _kbd_scancode_set[code];

	// update modifier/toggle states
	switch (key) {
		case KEY_LSHIFT: case KEY_RSHIFT:
			shift_down = !is_break;
			return;
		case KEY_LCTRL: case KEY_RCTRL:
			ctrl_down = !is_break;
			return;
		case KEY_LALT: case KEY_RALT:
			alt_down = !is_break;
			return;
		case KEY_CAPSLOCK:
			if (!is_break) {
				caps_on = !caps_on;
				_kbd_ring_buffer_push(key);
			}
			return;
		case KEY_KP_NUMLOCK:
			if (!is_break) {
				num_on = !num_on;
				_kbd_ring_buffer_push(key);
			}
			return;
		case KEY_SCROLLLOCK:
			if (!is_break) {
				scroll_on = !scroll_on;
				_kbd_ring_buffer_push(key);
			}
			return;

		default:
			break;
	}

	// only push keys on make code
	if (!is_break) {
		_kbd_ring_buffer_push(key);
	}
}

//! translates a keycode to its ascii representation, taking into account shift and capslock
char kbd_keycode_to_ascii (KBD_KEYCODE key) {
	// letters a-z
	if (key >= KEY_A && key <= KEY_Z) {
		char base = (char)key;
		bool upper = (shift_down ^ caps_on); // xor: either shift or capslock
		return upper ? (base - 'a' + 'A') : base;
	}

	// digits and punctuation
	switch (key) {
		case KEY_1: return shift_down ? '!' : '1';
		case KEY_2: return shift_down ? '@' : '2';
		case KEY_3: return shift_down ? '#' : '3';
		case KEY_4: return shift_down ? '$' : '4';
		case KEY_5: return shift_down ? '%' : '5';
		case KEY_6: return shift_down ? '^' : '6';
		case KEY_7: return shift_down ? '&' : '7';
		case KEY_8: return shift_down ? '*' : '8';
		case KEY_9: return shift_down ? '(' : '9';
		case KEY_0: return shift_down ? ')' : '0';
		case KEY_MINUS: return shift_down ? '_' : '-';
		case KEY_EQUAL: return shift_down ? '+' : '=';
		case KEY_BACKSLASH: return shift_down ? '|' : '\\';
		case KEY_SLASH: return shift_down ? '?' : '/';
		case KEY_DOT: return shift_down ? '>' : '.';
		case KEY_COMMA: return shift_down ? '<' : ',';
		case KEY_SEMICOLON: return shift_down ? ':' : ';';
		case KEY_QUOTE: return shift_down ? '"' : '\'';
		case KEY_GRAVE: return shift_down ? '~' : '`';
		case KEY_SPACE: return ' ';
		case KEY_TAB: return '\t';
		case KEY_RETURN: return '\n';
		case KEY_BACKSPACE: return '\b';
		default: return 0; // not printable
	}
}

//! get the last key from buffer (blocking mode)
KBD_ENTRY kbd_getlastkey_buf(void) {
	// spin until a key shows up
	while (_kbd_ring_buffer_empty()) {
		// busy wait, nothing else to do here
	}
	return _kbd_ring_buffer_pop();
}

//! simple state getters
bool kbd_get_shift(void) { return shift_down; }
bool kbd_get_ctrl(void) { return ctrl_down; }
bool kbd_get_alt(void) { return alt_down; }
bool kbd_get_capslock(void) { return caps_on; }
bool kbd_get_numlock(void) { return num_on; }
bool kbd_get_scrolllock(void) { return scroll_on; }
