#ifndef _PROC_PROCESS_H
#define _PROC_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <interrupts.h>
#include <mm/vmm.h>

#define PROCESS_NAME_MAX        64
#define PROCESS_PRI_MIN         0
#define PROCESS_PRI_MAX         10
#define PROCESS_PRI_DEFAULT     5

#define THREAD_STACK_SIZE       4096
#define DEFAULT_TIME_SLICE      5

struct process;
struct thread;

typedef struct process process_t;
typedef struct thread  thread_t;
typedef void (*thread_entry_t)(void* arg);

typedef enum thread_state {
	STATE_READY = 0,
	STATE_RUNNING,
	STATE_BLOCKED,
	STATE_SLEEPING,
	STATE_TERMINATED
} thread_state_t;

struct thread {
	uint32_t			 tid;          // Monotonically increasing thread id.
	thread_state_t		 state;        // Core scheduler state machine.
	int32_t				 priority;     // In this PA it's mostly informative.
	process_t*			 owner;        // Back-pointer to the parent process.
	thread_entry_t		 entry;        // Entry function the trampoline calls.
	void*				 arg;          // Argument passed to entry.
	uint8_t*			 kstack_base;  // Beginning of the kernel stack area.
	size_t				 kstack_size;  // Size of the stack allocation.
	interrupt_context_t* trap_frame;   // Saved registers/stack for resumes.
	uint32_t			 time_slice;   // Remaining ticks in the current quantum.
	uint32_t			 wake_tick;    // Used by sleep/block logic (future work).
	bool				 is_idle;      // Identifies the idle thread.
	thread_t*			 next_ready;   // Intrusive link for ready queue.
	thread_t*			 next_thread;  // Intrusive link for per-process list.
};

struct process {
	uint32_t	 pid;                // Process id assigned at creation.
	char		 name[PROCESS_NAME_MAX];
	int32_t		 priority;
	bool		 active;             // False once process_exit is called.
	int32_t		 exit_status;        // Exit code reported back to whoever waits.
	pagedir_t*	 address_space;      // Page directory cloned from kernel or parent.
	thread_t*	 main_thread;        // First thread created for the process.
	thread_t*	 thread_list;        // Head of intrusive thread list.
	process_t*	 next;               // Intrusive link for global process list.
};

void		process_create (process_t* process, const char* name, int32_t priority);
void		process_destroy (process_t* process);
int32_t		process_spawn (const char* filename);
int32_t		process_fork (void);
process_t*	process_find_by_pid (uint32_t pid);
void		process_exit (process_t* process, int32_t status);

thread_t*	thread_create (process_t* parent_process, thread_entry_t entry, void* arg);
int32_t		thread_destroy (thread_t* thread);
thread_t*	_get_main_thread (process_t* process);

void		scheduler_init (void);
void		scheduler_post (thread_t* thread);
void		scheduler_tick (interrupt_context_t* context);
thread_t*	scheduler_get_next_thread (void);
void		scheduler_switch_now (thread_t* next) __attribute__((noreturn));

thread_t*	get_current_thread (void);
process_t*	get_current_proc (void);

#endif // _PROC_PROCESS_H
