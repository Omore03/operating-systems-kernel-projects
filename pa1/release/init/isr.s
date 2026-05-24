/*******************************************************************************
 * 
 * @file 	isr.h
 * @author  
 * @brief
 * 
 * The stubs for the first 32 CPU exceptions and interrupts + irqs are declared
 *  here.
 * 
 * These are the standard CPU exceptions and interrupts that are defined by the
 *  x86 architecture. These ISRs will be linked externally via the assembly
 *  implementations.
 * 
 * Note that interrupts 0-31 are reserved for CPU exceptions and interrupts, 
 *  and are not used for user-defined interrupts.
 *  Beyond that, you can define your own interrupts in the range 32-255.
 * 
 * **Exception classification:**
 * - Faults: These exceptions can be handled by the operating system, allowing
 *  		 it to recover. Ret address of the instruction that caused the 
 * 			 fault is pushed onto the stack, instead of the next one.
 * - Traps:  A trap is an exception that is reported immediately following
 * 			 the execution of the trapping instruction. Ret address of the next
 * 			 instruction is pushed.
 * - Aborts: An abort is an exception that does not always report the precise
 * 			 location of the instruction that caused the abort. It is used for
 * 			 unrecoverable errors, such as hardware failures. No return address
 * 			 is pushed onto the stack.
 * 
*******************************************************************************/

KERNEL_CODE_SEGMENT = 0x08      /* Kernel code segment offset in the GDT */
KERNEL_DATA_SEGMENT = 0x10      /* Kernel data segment offset in the GDT */

.extern    interrupt_dispatch   /* Declare the external C handler for ISRs */

/* Interrupt handlers entry points will look something like this:
    .globl isr0
isr0:
    pushl $0              # push dummy error code (if CPU didn't)
    pushl $0              # push interrupt number
    jmp isr_common_handler
*/

/* =========================
   CPU exceptions: 0 .. 31
   ========================= */

.globl isr0
isr0:
    pushl $0
    pushl $0
    jmp isr_common_handler

.globl isr1
isr1:
    pushl $0
    pushl $1
    jmp isr_common_handler

.globl isr2
isr2:
    pushl $0
    pushl $2
    jmp isr_common_handler

.globl isr3
isr3:
    pushl $0
    pushl $3
    jmp isr_common_handler

.globl isr4
isr4:
    pushl $0
    pushl $4
    jmp isr_common_handler

.globl isr5
isr5:
    pushl $0
    pushl $5
    jmp isr_common_handler

.globl isr6
isr6:
    pushl $0
    pushl $6
    jmp isr_common_handler

.globl isr7
isr7:
    pushl $0
    pushl $7
    jmp isr_common_handler

.globl isr8                 /* double fault: CPU pushes error code */
isr8:
    pushl $8
    jmp isr_common_handler

.globl isr9
isr9:
    pushl $0
    pushl $9
    jmp isr_common_handler

.globl isr10                /* invalid TSS: CPU pushes error code */
isr10:
    pushl $10
    jmp isr_common_handler

.globl isr11                /* segment not present: CPU pushes error code */
isr11:
    pushl $11
    jmp isr_common_handler

.globl isr12                /* stack fault: CPU pushes error code */
isr12:
    pushl $12
    jmp isr_common_handler

.globl isr13                /* general protection: CPU pushes error code */
isr13:
    pushl $13
    jmp isr_common_handler

.globl isr14                /* page fault: CPU pushes error code */
isr14:
    pushl $14
    jmp isr_common_handler

.globl isr15
isr15:
    pushl $0
    pushl $15
    jmp isr_common_handler

.globl isr16
isr16:
    pushl $0
    pushl $16
    jmp isr_common_handler

.globl isr17                /* alignment check: CPU pushes error code */
isr17:
    pushl $17
    jmp isr_common_handler

.globl isr18
isr18:
    pushl $0
    pushl $18
    jmp isr_common_handler

.globl isr19
isr19:
    pushl $0
    pushl $19
    jmp isr_common_handler

.globl isr20
isr20:
    pushl $0
    pushl $20
    jmp isr_common_handler

.globl isr21
isr21:
    pushl $0
    pushl $21
    jmp isr_common_handler

.globl isr22
isr22:
    pushl $0
    pushl $22
    jmp isr_common_handler

.globl isr23
isr23:
    pushl $0
    pushl $23
    jmp isr_common_handler

.globl isr24
isr24:
    pushl $0
    pushl $24
    jmp isr_common_handler

.globl isr25
isr25:
    pushl $0
    pushl $25
    jmp isr_common_handler

.globl isr26
isr26:
    pushl $0
    pushl $26
    jmp isr_common_handler

.globl isr27
isr27:
    pushl $0
    pushl $27
    jmp isr_common_handler

.globl isr28
isr28:
    pushl $0
    pushl $28
    jmp isr_common_handler

.globl isr29
isr29:
    pushl $0
    pushl $29
    jmp isr_common_handler

.globl isr30                /* security/other: CPU pushes error code */
isr30:
    pushl $30
    jmp isr_common_handler

.globl isr31
isr31:
    pushl $0
    pushl $31
    jmp isr_common_handler

/* =========================
   IRQs (PIC): 32 .. 47
   ========================= */

.globl isr32
isr32:
    pushl $0
    pushl $32
    jmp isr_common_handler

.globl isr33
isr33:
    pushl $0
    pushl $33
    jmp isr_common_handler

.globl isr34
isr34:
    pushl $0
    pushl $34
    jmp isr_common_handler

.globl isr35
isr35:
    pushl $0
    pushl $35
    jmp isr_common_handler

.globl isr36
isr36:
    pushl $0
    pushl $36
    jmp isr_common_handler

.globl isr37
isr37:
    pushl $0
    pushl $37
    jmp isr_common_handler

.globl isr38
isr38:
    pushl $0
    pushl $38
    jmp isr_common_handler

.globl isr39
isr39:
    pushl $0
    pushl $39
    jmp isr_common_handler

.globl isr40
isr40:
    pushl $0
    pushl $40
    jmp isr_common_handler

.globl isr41
isr41:
    pushl $0
    pushl $41
    jmp isr_common_handler

.globl isr42
isr42:
    pushl $0
    pushl $42
    jmp isr_common_handler

.globl isr43
isr43:
    pushl $0
    pushl $43
    jmp isr_common_handler

.globl isr44
isr44:
    pushl $0
    pushl $44
    jmp isr_common_handler

.globl isr45
isr45:
    pushl $0
    pushl $45
    jmp isr_common_handler

.globl isr46
isr46:
    pushl $0
    pushl $46
    jmp isr_common_handler

.globl isr47
isr47:
    pushl $0
    pushl $47
    jmp isr_common_handler

.globl isr128
isr128:
    pushl $0          # dummy error code for a consistent context layout
    pushl $128        # interrupt number
    jmp isr_common_handler


/**
 * @brief Common ISR handler that saves the state, calls the C handler, 
 *          and restores the state. This function is called by all ISRs to
 *          handle the interrupt. It saves the registers, sets up the segment
 *          registers, calls the C handler (interrupt_dispatch), and restores
 *          the state before returning.
 */
.type isr_common_handler, @function
isr_common_handler:
    /* 1. save the GP registers (eax, ecx, edx, ebx, esp(old), ebp, esi, edi) */
    pusha

    /* 2. save the data segment register */
    push %ds

    /* 3. pass a pointer to the saved frame to the C dispatcher */
    pushl %esp
    call interrupt_dispatch
    addl $4, %esp

    /* 4. restore DS, then GP regs */
    pop %ds
    popa

    /* 5. drop [errcode][int_no] added by the per-ISR stubs (2 dwords) */
    addl $8, %esp

    /* 6. return from interrupt */
    iret
