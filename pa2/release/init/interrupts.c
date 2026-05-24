#include "interrupts.h"
#include "driver/pic.h"      // for pic_init() and pic_send_eoi()
#include "utils.h"           // for sti()
#include <stddef.h>          // for NULL

// The IDT itself (256 entries)
static idt_entry_t idt[256];

// Pointer to the IDT (for lidt)
static idt_ptr_t idt_ptr;

// Table of registered interrupt handlers (one per vector)
static interrupt_service_t interrupt_handlers[256];

// Helper: create a single IDT entry
void create_idt_entry(idt_entry_t *entry, uint32_t offset, uint16_t selector, uint8_t gate_type_attr) {
    entry->offset_low  = (uint16_t)(offset & 0xFFFF);
    entry->selector    = selector;
    entry->zero        = 0;
    entry->type_attr   = gate_type_attr;
    entry->offset_high = (uint16_t)((offset >> 16) & 0xFFFF);
}

// Initialize the IDT: set all entries to 0, then fill in the first 32 exceptions
void idt_init(void) {
    // Clear all entries
    for (int i = 0; i < 256; i++) {
        create_idt_entry(&idt[i], 0, 0, 0);
        interrupt_handlers[i] = NULL;
    }

    // Set up the first 32 entries (CPU exceptions)
    extern void isr0();
    extern void isr1();
    extern void isr2();
    extern void isr3();
    extern void isr4();
    extern void isr5();
    extern void isr6();
    extern void isr7();
    extern void isr8();
    extern void isr9();
    extern void isr10();
    extern void isr11();
    extern void isr12();
    extern void isr13();
    extern void isr14();
    extern void isr15();
    extern void isr16();
    extern void isr17();
    extern void isr18();
    extern void isr19();
    extern void isr20();
    extern void isr21();
    extern void isr22();
    extern void isr23();
    extern void isr24();
    extern void isr25();
    extern void isr26();
    extern void isr27();
    extern void isr28();
    extern void isr29();
    extern void isr30();
    extern void isr31();


    // Set up IRQ entries (32–47)
    extern void isr32();
    extern void isr33();
    extern void isr34();
    extern void isr35();
    extern void isr36();
    extern void isr37();
    extern void isr38();
    extern void isr39();
    extern void isr40();
    extern void isr41();
    extern void isr42();
    extern void isr43();
    extern void isr44();
    extern void isr45();
    extern void isr46();
    extern void isr47();


    // for syscall.c (irq 128)
    extern void isr128();

    void* irq_table[16] = {
        isr32, isr33, isr34, isr35,
        isr36, isr37, isr38, isr39,
        isr40, isr41, isr42, isr43,
        isr44, isr45, isr46, isr47
    };

    for (int i = 0; i < 16; i++) {
        create_idt_entry(&idt[32 + i], (uint32_t)irq_table[i], 0x08, 0x8E);
    }


    void* isr_table[32] = {
        isr0, isr1, isr2, isr3, isr4, isr5, isr6, isr7,
        isr8, isr9, isr10, isr11, isr12, isr13, isr14, isr15,
        isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
        isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
    };

    for (int i = 0; i < 32; i++) {
        create_idt_entry(&idt[i], (uint32_t)isr_table[i], 0x08, 0x8E); // 0x08 = kernel code, 0x8E = present, DPL0, 32-bit int gate
    }

    // Set up IDT pointer
    idt_ptr.limit = sizeof(idt) - 1;
    idt_ptr.base  = (uint32_t)&idt;

    // Load the IDT
    load_idt((uint32_t)&idt_ptr);

    create_idt_entry(&idt[0x80], (uint32_t)isr128, 0x08, 0xEE);
}

// Central dispatcher for all interrupts
void interrupt_dispatch(interrupt_context_t *context) {
    uint8_t int_no = (uint8_t)context->int_no;

    // If a handler is registered, call it
    if (interrupt_handlers[int_no]) {
        interrupt_handlers[int_no](context);
    } else {
        // No handler: could print/log, but keep it simple
        // (You can add a default handler here if you want)
    }

    // If this is a PIC interrupt (IRQ 0-15, vectors 32-47), send EOI
    if (int_no >= 32 && int_no <= 47) {
        pic_send_eoi(int_no);
    }
}

// Register a handler for a given interrupt number
void register_interrupt_handler(uint8_t int_no, interrupt_service_t routine) 
{
    interrupt_handlers[int_no] = routine;
}

// Unregister a handler
void unregister_interrupt_handler(uint8_t int_no) 
{
    interrupt_handlers[int_no] = NULL;
}

// Get the currently registered handler
interrupt_service_t get_interrupt_handler(uint8_t int_no) 
{
    return interrupt_handlers[int_no];
}

// Complete x86 interrupt system setup
void setup_x86_interrupts(void) 
{
    // Clear handler table
    for (int i = 0; i < 256; i++) interrupt_handlers[i] = NULL;

    // Initialize the PIC
    pic_init(0x20, 0x28);

    // Initialize the IDT
    idt_init();

    // Enable interrupts globally
    sti();
}