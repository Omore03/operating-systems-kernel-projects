#include <proc/tss.h>

#include <mem.h>
#include <string.h>
#include <stdbool.h>

#define LOG_MOD_NAME "TSS"
#define LOG_MOD_ENABLE 1
#include <log.h>

/* TSS exists so the CPU knows which kernel stack to jump to when a
 * privilege change happens.  We keep one global instance and wire it into the
 * GDT during early boot. */

// Single global TSS instance that the GDT entry references.
static tss_t g_tss;


/* tss_flush:
 * Thin wrapper around the `ltr` instruction.  You hand me the selector that
 * points at the TSS descriptor in the GDT and I tell the CPU to start using it. */
void tss_flush(uint16_t selector)
{
	asm volatile("ltr %0" : : "r"(selector));
}


/* tss_update_esp0:
 * Whenever the scheduler moves to a different thread we update esp0 so that an
 * upcoming privilege change (syscall/interrupt from user mode) uses the correct
 * kernel stack. */
void tss_update_esp0(uint32_t esp0)
{
	g_tss.esp0 = esp0;
}


/* tss_get_global:
 * Expose the singleton instance so other subsystems (like the GDT setup code)
 * can poke default segment selectors into it. */
tss_t* tss_get_global(void)
{
	return &g_tss;
}


/* tss_lazy_init:
 * First time someone needs the TSS we zero it out and program default segment
 * selectors.  After that we leave it alone and just update esp0. */
static void tss_lazy_init(void)
{
	static bool initialised = false;
	if (initialised) 
	{
		return;
	}

	memset(&g_tss, 0, sizeof(g_tss));
	g_tss.ss0 = 0x10; // Kernel data segment selector.
	g_tss.esp0 = KERNEL_STACK_EARLY;
	/* Other segment selectors include RPL=3 so privilege transitions into user
	 * mode work properly once we have ring-3 code. */
	g_tss.cs         = 0x08 | 0x3;
	g_tss.ss = g_tss.ds = g_tss.es = g_tss.fs = g_tss.gs = 0x10 | 0x3;
	g_tss.iomap_base = sizeof(tss_t);

	initialised = true;
}


/* tss_init_if_needed:
 * Public wrapper that makes sure the TSS got initialised before use. */
void tss_init_if_needed(void)
{
	tss_lazy_init();
}
