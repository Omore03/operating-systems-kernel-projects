#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <init/gdt.h>
// #include <interrupts.c>
#include <interrupts.h>
#include <driver/keyboard.h>
#include "init/syscall.h"
#include <init/tty.h>
#include <mm/kmm.h>
#include <mm/vmm.h>
#include <mm/kheap.h>
#define LOG_MOD_NAME "KMAIN"
#define LOG_MOD_ENABLE 1
#include <log.h>

#define KHEAP_BASE  ((void*)(0xC2000000))  // start address for heap
#define KHEAP_SIZE  (1u << 20) 

extern heap_t kernel_heap;   // defined in kmain.c after kheap_init()


#ifdef TESTING
extern void start_tests ();
#endif

//! this is currently a kernel commandline, built for debugging kernel
//! add debug commands as needed to the shell interpreter
extern void shell ();
static void hlt ();			//! halts the CPU and disables interrupts

//! helper to zero out the BSS section
static void zero_bss ();

static void show_boot_banner(void);

void kmain()
{
    zero_bss();

    // 1. Initialize TTY first (so VGA + printing works)
    tty_init();
    terminal_clear_scr();
    terminal_reset_color();

    show_boot_banner(); 

    LOG_P("[BOOT] Setting up GDT...\n");
    gdt_init_flat_protected();

    LOG_P("[BOOT] Configuring Interrupt Descriptor Tables (IDT)...\n");
    setup_x86_interrupts();

    LOG_P("[BOOT] Initializing Keyboard driver...\n");
    kbd_init();

    LOG_P("[BOOT] Setting up Syscalls...\n");
    syscall_init();

    LOG_P("[BOOT] Initializing Physical Memory Manager (KMM)...\n");
    kmm_init();

    LOG_P("[BOOT] Setting up Virtual Memory Manager (VMM)...\n");
    vmm_init();

    LOG_P("[BOOT] Initializing Kernel Heap (KHEAP)...\n");
    kheap_init(get_kernel_heap(), KHEAP_BASE, KHEAP_SIZE, KHEAP_SIZE, true, false);
    //kheap_stats(get_kernel_heap());

	
	//shell();

#ifdef TESTING
    LOG_P("[BOOT] Running kernel self-tests...\n");
    start_tests();
#else
    LOG_P("[BOOT] Launching shell...\n");
	show_boot_banner();
    shell();
	
#endif

    LOG_P("[BOOT] System initialized successfully. Halting CPU.\n");
    hlt();
}



static void zero_bss () {

	extern char kbss_start, kbss_end; // from linker script
	memset (&kbss_start, 0, &kbss_end - &kbss_start);

}

void hlt () {
	
	asm volatile ("cli; hlt");

}

static void show_boot_banner(void)
{
    terminal_clear_scr();
    terminal_reset_color();

    LOG_COLORED(VGA_COLOR_LIGHT_GREEN,
        "--------------------------------------------------\n"
        "         OS Kernel\n"
        "--------------------------------------------------\n"
        " Version : PA2 (bohot mushkil tha bhai)\n"
        " Author  : Omore\n"
        "--------------------------------------------------\n"
    );
}