/**
 * @file process.c
 * @brief Implements the process, thread and scheduler layer described in PA3.
 *
 * The code below is intentionally verbose with comments so it doubles as a
 * running explanation of the scheduling strategy, as requested in the prompt.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define LOG_MOD_NAME 	"SCH"
#define LOG_MOD_ENABLE  1

#include <log.h>
#include <mm/kheap.h>
#include <mm/vmm.h>
#include <proc/process.h>
#include <proc/tss.h>
#include <utils.h>

/**
 * @brief Local helper to align an address down, used for stack alignment.
 */
static inline uintptr_t align_down (uintptr_t addr, uintptr_t align_value)
{
	return addr & ~(align_value - 1);
}

/**
 * @brief Internal scheduler bookkeeping structure that keeps all the knobs in one place.
 *
 * Rather than spread globals everywhere we keep the counters, ready queue and pointers
 * to important processes/threads bundled together.
 */
typedef struct scheduler_state {
	bool		initialized;
	uint32_t	next_pid;
	uint32_t	next_tid;

	process_t*	process_list;

	thread_t*	current_thread;
	process_t*	current_process;

	thread_t*	ready_head;
	thread_t*	ready_tail;

	thread_t*	pending_next;

	process_t	bootstrap_process;
	thread_t	bootstrap_thread;

	process_t	idle_process;
	thread_t*	idle_thread;

	pagedir_t*	active_dir;
} scheduler_state_t;

static scheduler_state_t	scheduler;

/* -------------------------------------------------------------------------- */
/*                      Helper function declarations                          */
/* -------------------------------------------------------------------------- */

/**
 * @brief Tiny idle thread entry function that simply halts until the next interrupt.
 *
 * This keeps the CPU busy doing nothing whenever the ready queue is empty.
 */
static void idle_thread_entry (void* arg);

/**
 * @brief Kernel thread trampoline so we can hand arbitrary entry functions to thread_create.
 *
 * The trampoline grabs the current thread, calls the user supplied entry function and if
 * it ever returns marks the thread as terminated before blocking in a halt loop.  The next
 * timer interrupt will notice the state change and switch us away.
 */
static void thread_trampoline (void);

/**
 * @brief Adds a thread to the tail of the ready queue if it is eligible to run.
 */
static void scheduler_enqueue_ready (thread_t* thread);

/**
 * @brief Removes the head of the ready queue and returns it, or NULL if empty.
 */
static thread_t* scheduler_dequeue_ready (void);

/**
 * @brief Removes a particular thread from the ready queue when we destroy it.
 */
static void scheduler_remove_from_ready (thread_t* thread);

/**
 * @brief Inserts a process into the global process list so process_find_by_pid works.
 */
static void process_list_insert (process_t* process);

/**
 * @brief Removes a process from the global process list.
 */
static void process_list_remove (process_t* process);

/**
 * @brief Removes a thread from its owning process' thread list.
 */
static void process_detach_thread (process_t* process, thread_t* thread);

/**
 * @brief Helper that updates bookkeeping when a thread transitions to TERMINATED.
 */
static void scheduler_cleanup_terminated (thread_t* thread);

/**
 * @brief Assembly helper that finishes an interrupt by restoring the provided context.
 *
 * The timer handler calls this once the scheduler decided which thread should run next.
 */
static void scheduler_jump_to_context (interrupt_context_t* frame) __attribute__((noreturn));

/**
 * @brief Ensures the bootstrap "current" thread exists before the scheduler starts running.
 */
static void scheduler_init_bootstrap (void);

/**
 * @brief Prepares the idle thread/process so we always have something to run.
 */
static void scheduler_init_idle (void);

/**
 * @brief Convenience helper to check if the scheduler is ready before servicing requests.
 */
static inline bool scheduler_ready (void)
{
	return scheduler.initialized && scheduler.current_thread != NULL;
}

/* -------------------------------------------------------------------------- */
/*                            Helper definitions                              */
/* -------------------------------------------------------------------------- */

/* idle_thread_entry:
 * When nothing else can run, the scheduler drops into this loop so the CPU
 * can conserve power until the next interrupt wakes it up. */
static void idle_thread_entry (void* arg)
{
	(void) arg;
	/* The idle thread is what we run when no real work is queued.  `hlt`
	 * pauses the CPU until the next interrupt so we do not waste cycles. */
	while (1) 
	{
		asm volatile ("hlt");
	}
}

/* thread_trampoline:
 * Every freshly created thread begins execution here.  I immediately jump into
 * the real entry function and, once it finishes, mark the thread as terminated
 * so the scheduler will stop touching it. */
static void thread_trampoline (void)
{
	/* Newly created threads always start executing here. */
	sti (); /* Enable preemption as soon as possible. */
	thread_t* self = get_current_thread ();
	if (self && self->entry) 
	{
		/* Jump into the caller-provided entry point. */
		self->entry (self->arg);
	}

	cli ();
	if (self) 
	{
		/* If the entry routine returns we flag the thread as terminated so the
		 * scheduler can clean it up on the next tick. */
		self->state = STATE_TERMINATED;
	}
	sti ();

	while (1) 
	{
		/* Sit in a halt loop until the scheduler switches us out. */
		asm volatile ("hlt");
	}
}

/* scheduler_enqueue_ready:
 * Append a thread to the tail of the ready queue so round-robin order stays
 * intact.  We skip idle/terminated threads because they have special handling. */
static void scheduler_enqueue_ready (thread_t* thread)
{
	if (!thread || thread->state == STATE_TERMINATED || thread == scheduler.idle_thread) 
	{
		/* Ignore bogus pointers and keep the idle thread out of the queue; we
		 * only run it when the ready list empties out. */
		return;
	}

	thread->next_ready = NULL;
	if (!scheduler.ready_head) 
	{
		scheduler.ready_head = scheduler.ready_tail = thread;
	} 

	else 
	{
		scheduler.ready_tail->next_ready = thread;
		scheduler.ready_tail = thread;
	}
}

/* scheduler_dequeue_ready:
 * Pop a thread from the head of the ready queue.  Returns NULL when nobody is
 * waiting which tells the caller to fall back to the idle thread. */
static thread_t* scheduler_dequeue_ready (void)
{
	thread_t* head = scheduler.ready_head;
	if (!head) {
		/* Nobody waiting to run. */
		return NULL;
	}

	scheduler.ready_head = head->next_ready;
	if (!scheduler.ready_head) {
		scheduler.ready_tail = NULL;
	}
	head->next_ready = NULL;
	return head;
}




/* scheduler_remove_from_ready:
 * Sometimes we have to yank a thread from the ready queue (destroy, block etc.)
 * so this helper walks the single linked list and unlinks it if present. */
static void scheduler_remove_from_ready (thread_t* thread)
{
	if (!thread || !scheduler.ready_head) {
		/* Removing from an empty queue is a no-op. */
		return;
	}

	thread_t* prev = NULL;
	thread_t* cur  = scheduler.ready_head;
	while (cur) {
		if (cur == thread) {
			if (prev) {
				prev->next_ready = cur->next_ready;
			} else {
				scheduler.ready_head = cur->next_ready;
			}
			if (scheduler.ready_tail == cur) {
				scheduler.ready_tail = prev;
			}
			cur->next_ready = NULL;
			return;
		}
		prev = cur;
		cur  = cur->next_ready;
	}
}

/* process_list_insert:
 * Keep a tiny intrusive list of all processes around so helpers can look them
 * up by pid or iterate later. */
static void process_list_insert (process_t* process)
{
	if (!process) {
		return;
	}
	/* Head insert keeps the code simple and order does not matter for now. */
	process->next = scheduler.process_list;
	scheduler.process_list = process;
}

/* process_list_remove:
 * Remove a process from the global list when it is destroyed. */
static void process_list_remove (process_t* process)
{
	if (!process) {
		return;
	}

	process_t* prev = NULL;
	process_t* cur  = scheduler.process_list;
	while (cur) {
		if (cur == process) {
			if (prev) {
				prev->next = cur->next;
			} else {
				scheduler.process_list = cur->next;
			}
			cur->next = NULL;
			return;
		}
		prev = cur;
		cur  = cur->next;
	}
}

/* process_detach_thread:
 * Helper for unlinking a thread from its parent process' thread list. */
static void process_detach_thread (process_t* process, thread_t* thread)
{
	if (!process || !thread) {
		return;
	}
	/* Simple linear removal; these thread lists stay short in this kernel. */

	thread_t* prev = NULL;
	thread_t* cur  = process->thread_list;
	while (cur) {
		if (cur == thread) {
			if (prev) {
				prev->next_thread = cur->next_thread;
			} else {
				process->thread_list = cur->next_thread;
			}
			cur->next_thread = NULL;
			if (process->main_thread == thread) {
				process->main_thread = process->thread_list;
			}
			return;
		}
		prev = cur;
		cur  = cur->next_thread;
	}
}

/* scheduler_cleanup_terminated:
 * Called right after a thread marks itself TERMINATED so we stop tracking it in
 * the owning process. */
static void scheduler_cleanup_terminated (thread_t* thread)
{
	if (!thread) {
		return;
	}

	/* At this point the thread has voluntarily stopped running, so we simply
	 * unlink it from its owning process.  The memory will be reclaimed when
	 * something calls thread_destroy(). */
	process_detach_thread (thread->owner, thread);
}

/* scheduler_jump_to_context:
 * Finish the context switch by restoring the trap frame the ISR saved earlier.
 * This function never returns because iret jumps right into the target thread. */
static void scheduler_jump_to_context (interrupt_context_t* frame)
{
	if (!frame) {
		LOG_ERROR ("scheduler_jump_to_context called with NULL frame\n");
		while (1) {
			asm volatile ("hlt");
		}
	}

	/* The interrupt prologue already saved a trap frame for us.  To resume the
	 * chosen thread we load that address into esp and unwind the stack exactly
	 * as the ISR epilogue would.  The final iret pops eip/cs/eflags/esp/ss and
	 * execution continues inside the selected thread. */
	asm volatile (
		"movl %0, %%esp	\n"
		"pop %%eax		\n"
		"mov %%eax, %%ds\n"
		"mov %%eax, %%es\n"
		"mov %%eax, %%fs\n"
		"mov %%eax, %%gs\n"
		"popa			\n"
		"add $8, %%esp	\n"
		"iret			\n"
		:
		: "r" (frame)
		: "eax", "memory"
	);

	__builtin_unreachable();
}

/* scheduler_init_bootstrap:
 * Fabricate a process/thread pair for the already-running kernel so the rest
 * of the scheduler can pretend everything started from a normal thread. */
static void scheduler_init_bootstrap (void)
{
	memset (&scheduler.bootstrap_process, 0, sizeof (scheduler.bootstrap_process));
	memset (&scheduler.bootstrap_thread, 0, sizeof (scheduler.bootstrap_thread));

	scheduler.bootstrap_process.pid          = scheduler.next_pid++;
	scheduler.bootstrap_process.priority     = PROCESS_PRI_MAX;
	strncpy (scheduler.bootstrap_process.name, "kernel", PROCESS_NAME_MAX);
	scheduler.bootstrap_process.active       = true;
	scheduler.bootstrap_process.address_space = vmm_get_current_pagedir ();
	scheduler.bootstrap_process.thread_list  = &scheduler.bootstrap_thread;
	scheduler.bootstrap_process.main_thread  = &scheduler.bootstrap_thread;

	scheduler.bootstrap_thread.tid        = scheduler.next_tid++;
	scheduler.bootstrap_thread.state      = STATE_RUNNING;
	scheduler.bootstrap_thread.priority   = PROCESS_PRI_MAX;
	scheduler.bootstrap_thread.owner      = &scheduler.bootstrap_process;
	scheduler.bootstrap_thread.time_slice = DEFAULT_TIME_SLICE;

	process_list_insert (&scheduler.bootstrap_process);

	/* Pretend the kernel is already the "current" process/thread so lookup
	 * helpers always have something meaningful to return. */
	scheduler.current_process = &scheduler.bootstrap_process;
	scheduler.current_thread  = &scheduler.bootstrap_thread;
	scheduler.active_dir      = scheduler.bootstrap_process.address_space;
}

/* scheduler_init_idle:
 * Build the idle process/thread combo so the ready queue always has a fallback. */
static void scheduler_init_idle (void)
{
	memset (&scheduler.idle_process, 0, sizeof (scheduler.idle_process));
	scheduler.idle_process.pid      = 0;
	scheduler.idle_process.priority = PROCESS_PRI_MIN;
	strncpy (scheduler.idle_process.name, "idle", PROCESS_NAME_MAX);
	scheduler.idle_process.active   = true;
	scheduler.idle_process.address_space = vmm_get_current_pagedir ();

	thread_t* idle = thread_create (&scheduler.idle_process, idle_thread_entry, NULL);
	if (!idle) {
		LOG_ERROR ("failed to create idle thread\n");
		while (1) {
			/* Without an idle thread the scheduler cannot function, so panic. */
			asm volatile ("hlt");
		}
	}

	idle->is_idle = true;
	scheduler.idle_process.thread_list = idle;
	scheduler.idle_process.main_thread = idle;
	scheduler.idle_thread = idle;
}

/* -------------------------------------------------------------------------- */
/*                        Public API implementations                          */
/* -------------------------------------------------------------------------- */

/* scheduler_init:
 * Kick off the scheduler by setting up the bootstrap thread (the one currently
 * running inside kmain) plus the idle thread.  Safe to call more than once in
 * case somebody wants to reset subsystems. */
void scheduler_init (void)
{
	if (scheduler.initialized) {
		/* Someone already ran the setup, nothing to do. */
		return;
	}

	memset (&scheduler, 0, sizeof (scheduler));

	scheduler.next_pid = 1;
	scheduler.next_tid = 1;

	scheduler_init_bootstrap ();
	scheduler_init_idle ();

	scheduler.initialized = true;
}

/* get_current_thread:
 * Super straightforward accessor for whatever thread the scheduler last
 * switched to. */
thread_t* get_current_thread (void)
{
	return scheduler.current_thread;
}

/* get_current_proc:
 * Sister helper for the owning process of the current thread. */
process_t* get_current_proc (void)
{
	return scheduler.current_process;
}

/* scheduler_post:
 * Called when a thread transitions from BLOCKED/SLEEPING to READY.  We add it
 * to the ready queue and reset its quantum so it can run soon. */
void scheduler_post (thread_t* thread)
{
	if (!scheduler_ready () || !thread) 
	{
		return;
	}

	cli ();
	if (thread->state == STATE_READY || thread->state == STATE_RUNNING || thread->state == STATE_TERMINATED) 
		{
		/* Already queued, currently executing, or dead — nothing to do. */
		sti ();
		return;
	}

	/* Tag thread as READY and give it a fresh time slice so the round-robin
	 * logic knows it has not run yet. */
	thread->state      = STATE_READY;
	thread->time_slice = DEFAULT_TIME_SLICE;
	scheduler_enqueue_ready (thread);
	sti ();
}

/* scheduler_tick:
 * Runs inside the timer interrupt.  Saves the interrupted trap frame, updates
 * accounting, and decides whether the current thread should yield. */
void scheduler_tick (interrupt_context_t* context)
{
	if (!scheduler_ready () || !context) 
	{
		return;
	}

	thread_t* current = scheduler.current_thread;
	current->trap_frame = context;

	if (current->state == STATE_RUNNING && current != scheduler.idle_thread) 
	{
		if (current->time_slice > 0) 
		{
			current->time_slice--;
		}
	}

	bool need_switch = false;

	if (current->state == STATE_TERMINATED) 
	{
		/* Threads that called thread_exit() (or returned) must vanish asap. */
		scheduler_cleanup_terminated (current);
		need_switch = true;
	} 
	else if (current->state == STATE_BLOCKED || current->state == STATE_SLEEPING) 
	{
		/* A blocked thread explicitly yielded the CPU. */
		need_switch = true;
	} 
	else if (current->state == STATE_RUNNING && current != scheduler.idle_thread && current->time_slice == 0 && scheduler.ready_head != NULL) 
	{
		/* Time slice expired and we have somebody waiting. */
		need_switch = true;
	} 
	else if (current == scheduler.idle_thread && scheduler.ready_head != NULL) 
	{
		/* Idle should immediately step aside if real work appears. */
		need_switch = true;
	}

	if (!need_switch) 
	{
		return;
	}

	if (current->state == STATE_RUNNING && current != scheduler.idle_thread && current->state != STATE_TERMINATED) 
	{
		current->state      = STATE_READY;
		current->time_slice = DEFAULT_TIME_SLICE;
		scheduler_enqueue_ready (current);
	}

	thread_t* next = scheduler_dequeue_ready ();
	if (!next) 
	{
		/* No user threads ready, so fall back to the idle one. */
		next = scheduler.idle_thread;
	}

	if (next == current) 
	{
		/* Only one runnable thread, so keep executing it. */
		next->state      = STATE_RUNNING;
		next->time_slice = DEFAULT_TIME_SLICE;
		return;
	}

	next->state      = STATE_RUNNING;
	next->time_slice = DEFAULT_TIME_SLICE;
	scheduler.pending_next = next;
}

/* scheduler_get_next_thread:
 * After scheduler_tick() chooses a replacement thread it stashes it here; the
 * timer handler calls this to know whom to switch to. */
thread_t* scheduler_get_next_thread (void)
{
	thread_t* next = scheduler.pending_next;
	scheduler.pending_next = NULL;
	return next;
}

/* scheduler_switch_now:
 * Perform the actual context switch by pointing ESP at the next thread's trap
 * frame and jumping back through the ISR epilogue. */
void scheduler_switch_now (thread_t* next)
{
	/* We only get here when scheduler_tick() picked a replacement.  Interrupts
	 * stay disabled until we finish juggling stacks and page tables. */
	cli ();

	scheduler.current_thread  = next;
	scheduler.current_process = next->owner;

	if (next->owner && next->owner->address_space && scheduler.active_dir != next->owner->address_space) 
	{
		vmm_switch_pagedir (next->owner->address_space);
		scheduler.active_dir = next->owner->address_space;
	}

	if (next->kstack_base) 
	{
		uint32_t esp0 = (uint32_t) (next->kstack_base + next->kstack_size);
		/* Update the hardware TSS so privilege transitions know which kernel
		 * stack this thread owns. */
		tss_update_esp0 (esp0);
	}

	interrupt_context_t* frame = next->trap_frame;
	scheduler_jump_to_context (frame);
}

/* process_create:
 * Fill in a fresh PCB structure and attach a default main thread so the caller
 * can later point it at code and schedule it. */
void process_create (process_t* process, const char* name, int32_t priority)
{
	if (!process) 
	{
		return;
	}

	memset (process, 0, sizeof (*process));
	process->pid       = scheduler.next_pid++;
	process->priority  = priority;
	process->priority  = process->priority < PROCESS_PRI_MIN ? PROCESS_PRI_MIN : process->priority;
	process->priority  = process->priority > PROCESS_PRI_MAX ? PROCESS_PRI_MAX : process->priority;
	process->active    = true;
	process->exit_status = 0;
	process->address_space = vmm_get_current_pagedir ();

	if (name) 
	{
		/* Keep the provided name for debugging prints. */
		strncpy (process->name, name, PROCESS_NAME_MAX - 1);
		process->name[PROCESS_NAME_MAX - 1] = '\0';
	}

	process_list_insert (process);

	/* Every process starts with one main thread.  The caller can later set its
	 * entry point or manipulate the trap frame before scheduling it. */
	thread_t* main_thread = thread_create (process, NULL, NULL);
	process->main_thread  = main_thread;
}

/* process_destroy:
 * Walk every thread that belongs to the process, free their stacks/TCBs, and
 * drop the PCB from the global list. */
void process_destroy (process_t* process)
{
	if (!process) 
	{
		return;
	}

	cli ();
	thread_t* thread = process->thread_list;
	while (thread) 
	{
		thread_t* next = thread->next_thread;
		if (thread != scheduler.current_thread) 
		{
			/* Remove the thread from the ready queue (if present) and release
			 * its stack.  We skip the currently running thread because it will
			 * be cleaned up when it yields. */
			scheduler_remove_from_ready (thread);
			if (thread->kstack_base) 
			{
				free (thread->kstack_base);
			}
			free (thread);
		}
		thread = next;
	}
	process->thread_list = NULL;
	process->main_thread = NULL;
	process->active      = false;
	process_list_remove (process);
	sti ();
}

/* process_spawn:
 * Placeholder for the eventual spawn implementation. */
int32_t process_spawn (const char* filename)
{
	(void) filename;
	return -1;
}

/* process_fork:
 * Placeholder for fork once we add full process cloning. */
int32_t process_fork (void)
{
	return -1;
}

/* process_find_by_pid:
 * Linear search through the PCB list; good enough for this small kernel. */
process_t* process_find_by_pid (uint32_t pid)
{
	process_t* cur = scheduler.process_list;
	while (cur) {
		if (cur->pid == pid) {
			return cur;
		}
		cur = cur->next;
	}
	return NULL;
}

/* process_exit:
 * Mark a PCB inactive and stash the exit status. */
void process_exit (process_t* process, int32_t status)
{
	if (!process) 
	{
		return;
	}

	/* In this PA exiting simply marks the PCB and records a status code; no
	 * wait/parent tracking yet. */
	process->exit_status = status;
	process->active      = false;
}

/* _get_main_thread:
 * Simple access helper for the first thread of a process. */
thread_t* _get_main_thread (process_t* process)
{
	if (!process) 
	{
		return NULL;
	}
	return process->main_thread;
}

/* thread_create:
 * Allocate a TCB + kernel stack, set up a fake trap frame so the trampoline can
 * run, and hook the thread into its parent process. */
thread_t* thread_create (process_t* parent_process, thread_entry_t entry, void* arg)
{
	if (!parent_process) 
	{
		return NULL;
	}

	thread_t* thread = malloc (sizeof (thread_t));
	if (!thread) 
	{
		return NULL;
	}
	memset (thread, 0, sizeof (*thread));

	uint8_t* stack = malloc (THREAD_STACK_SIZE);
	if (!stack) 
	{
		free (thread);
		return NULL;
	}
	/* Our "kernel stack" is just a simple heap allocation; the trampoline
	 * relies on it being page-aligned-ish so we round down the top address. */

	uintptr_t stack_top = (uintptr_t) (stack + THREAD_STACK_SIZE);
	stack_top = align_down (stack_top, sizeof (uint32_t));

	interrupt_context_t* frame = (interrupt_context_t*) (stack_top - sizeof (interrupt_context_t));
	memset (frame, 0, sizeof (*frame));

	frame->ds    = 0x10;
	frame->cs    = 0x08;
	frame->ss    = 0x10;
	frame->eflags = 0x202;
	frame->eip   = (uint32_t) thread_trampoline;
	frame->useresp = (uint32_t) stack_top;

	thread->tid          = scheduler.next_tid++;
	/* New threads begin life blocked so that caller decides when to hand them
	 * to the scheduler via scheduler_post(). */
	thread->state        = STATE_BLOCKED;
	thread->priority     = parent_process->priority;
	thread->owner        = parent_process;
	thread->entry        = entry; /* May be NULL for helper threads. */
	thread->arg          = arg;
	thread->kstack_base  = stack;
	thread->kstack_size  = THREAD_STACK_SIZE;
	thread->trap_frame   = frame;
	thread->time_slice   = DEFAULT_TIME_SLICE;
	thread->is_idle      = false;
	/* Prepend the thread to the owning process' linked list. */
	thread->next_thread  = parent_process->thread_list;
	parent_process->thread_list = thread;

	if (!parent_process->main_thread) {
		parent_process->main_thread = thread;
	}

	return thread;
}

/* thread_destroy:
 * Remove a thread from scheduler structures and free its stack/TCB. */
int32_t thread_destroy (thread_t* thread)
{
	if (!thread || thread == scheduler.current_thread) 
	{
		/* Prevent accidental self-destruction; the running thread should call
		 * thread_exit instead. */
		return -1;
	}

	cli ();
	/* The thread might be queued somewhere, so remove outstanding scheduler
	 * references under the protection of disabled interrupts. */
	scheduler_remove_from_ready (thread);
	process_detach_thread (thread->owner, thread);
	sti ();

	if (thread->kstack_base) 
	{
		free (thread->kstack_base);
	}
	free (thread);
	return 0;
}
