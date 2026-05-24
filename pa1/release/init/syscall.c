// proc/syscall.c
// simple + complete syscall implementation (sec 7)

#include <stdint.h>
#include <stddef.h>
#include <interrupts.h>     // for interrupt_context_t, register_interrupt_handler
#include <init/syscall.h>   // syscall numbers
#include <init/tty.h>       // terminal_read, terminal_write

// -----------------------------------------------------------------------------
// dispatch table: index is syscall number, entry is function pointer
typedef uint32_t (*syscall_func)(uint32_t, uint32_t, uint32_t);
static syscall_func syscall_table[3];  // READ, WRITE, FORK

// -----------------------------------------------------------------------------
// syscall_init()
// - register syscall handler at vector 0x80
// - set up dispatch table
void syscall_init(void) {
    register_interrupt_handler(0x80, syscall_handler);
    syscall_table[SYSCALL_READ]  = (syscall_func)read;
    syscall_table[SYSCALL_WRITE] = (syscall_func)write;
    syscall_table[SYSCALL_FORK]  = 0; // not implemented
}

// -----------------------------------------------------------------------------
// syscall_handler()
// - gets called when int $0x80 triggers
// - eax = syscall number, ebx/ecx/edx = args
// - put return value back into eax
void syscall_handler(interrupt_context_t *ctx) {
    uint32_t nr   = ctx->eax;
    uint32_t arg1 = ctx->ebx;
    uint32_t arg2 = ctx->ecx;
    uint32_t arg3 = ctx->edx;

    if (nr >= 3 || syscall_table[nr] == 0) {
        ctx->eax = (uint32_t)-1;  // invalid syscall
        return;
    }

    ctx->eax = syscall_table[nr](arg1, arg2, arg3);
}

// -----------------------------------------------------------------------------
// syscall implementations (kernel side)

uint32_t read(char *buffer, uint32_t size) {
    if (!buffer || size == 0) return 0;
    terminal_read(buffer, size);
    return size;
}

uint32_t write(const char *buffer, uint32_t size) {
    if (!buffer || size == 0) return 0;
    terminal_write(buffer, size);
    return size;
}
