/*
 * Quick note to self:
 * This file is me talking to the PIT (programmable interval timer) so that the
 * kernel gets a steady stream of IRQ0 interrupts.  Those timer ticks keep a
 * global clock, wake up the scheduler, and let me spin-wait for small delays.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <driver/pic.h>
#include <driver/timer.h>
#include <proc/process.h>
#include <utils.h>

#define LOG_MOD_NAME 	"TIM"
#define LOG_MOD_ENABLE  1
#include <log.h>

/** Constant input clock for the PIT in Hz. */
#define PIT_INPUT_FREQUENCY    1193182U
/** default freq. */
#define DEFAULT_TIMER_FREQUENCY 1000U

/* Track whether the PIT already got configured; kmain might call init more than
 * once when we restart subsystems, so this flag keeps us from double-programming
 * the hardware. */
static bool         g_timer_initialized = false;
/**
 * @brief Cached frequency so helpers (sleep) can translate ticks to time.
 */
static uint32_t     g_timer_frequency   = 0;
/**
 * @brief Monotonic tick counter incremented by the IRQ0 handler.
 */
static volatile uint32_t g_system_ticks = 0;

/* -------------- Internal helpers ----------------------------------------------------- */

/* turning Hz into a PIT divisor.
 * The PIT counts down a 16-bit value, so we clamp our math into that range and
 * treat 0 as 65536 (the PIT's quirk). */
static inline uint16_t pit_compute_divisor (uint32_t frequency)
{
	if (frequency == 0) 
	{
		return 0;
	}

	uint32_t divisor = PIT_INPUT_FREQUENCY / frequency;
	if (divisor == 0) 
	{
		divisor = 1;
	} 

	else if (divisor > 0xFFFF) 
	{
		divisor = 0xFFFF;
	}

	return (uint16_t) divisor;
}

/* program the PIT and hook IRQ0 so the scheduler gets ticks. */
void init_system_timer (uint32_t frequency)
{
	if (frequency == 0) 
	{
		frequency = DEFAULT_TIMER_FREQUENCY;
	}

	uint16_t divisor = pit_compute_divisor (frequency);

	/* Program channel 0 for square wave generation with both bytes.  The access
	 * and mode bits together specify: channel 0, write low then high byte, and
	 * square wave generator mode so we get a steady periodic interrupt. */
	outb (PIT_SELECT_CHANNEL0 | PIT_ACCESS_MODE_LO_HI | PIT_MODE_SQUARE_WAVE | PIT_BINARY_MODE, PIT_COMMAND_PORT);

	/* The PIT expects the divisor split into two writes. */
	outb (LOW_BYTE (divisor), PIT_CHANNEL0_DATA_PORT);
	outb (HIGH_BYTE (divisor), PIT_CHANNEL0_DATA_PORT);

	register_interrupt_handler (IRQ0_TIMER, _timer_interrupt_handler);

	g_timer_frequency   = frequency;
	g_system_ticks      = 0;
	g_timer_initialized = true;

	LOG_P ("PIT configured at %u Hz (divisor=%u)\n", frequency, divisor);
}

/* Tiny getter: hand back the current tick count.
 * I mask interrupts briefly so IRQ0 doesn't race the load. */
uint32_t get_system_tick_count (void)
{
	uint32_t ticks;
	cli ();
	ticks = g_system_ticks;
	sti ();
	return ticks;
}

/* convert ms to PIT ticks and spin until the clock catches up. */
void sleep (uint32_t ms)
{
	if (ms == 0) 
	{
		return;
	}

	if (!g_timer_initialized || g_timer_frequency == 0) 
	{
		/* Fall back to a crude delay if the PIT isnoot up yet. */
		volatile uint32_t dummy = 0;
		for (uint32_t i = 0; i < ms * 100000; i++)
		{
			dummy++;
		}
		(void) dummy;
		return;
	}

	uint32_t ticks_needed = (g_timer_frequency * ms + 999U) / 1000U;
	uint32_t target_tick  = get_system_tick_count () + ticks_needed;

	while (get_system_tick_count () < target_tick) 
	{
		asm volatile ("pause");
	}
}

/* This is the actual IRQ0 handler.
 * Every tick I bump our counter, nudge the scheduler, tell the PIC we r done,
 * and if the scheduler picked a new thread I immediately switch to it. */
void _timer_interrupt_handler (interrupt_context_t* context)
{
	g_system_ticks++;

	scheduler_tick (context);

	pic_send_eoi (IRQ0_TIMER);

	thread_t* next = scheduler_get_next_thread ();
	if (next) 
	{
		scheduler_switch_now (next);
	}
}
