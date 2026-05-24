#ifndef _KHEAP_H
#define _KHEAP_H

//*****************************************************************************
//*
//*  @file		[kheap.h]
//*  @author    
//*  @brief		Kernel Heap Management Header
//*  @version	
//*
//****************************************************************************/
//-----------------------------------------------------------------------------
// 		REQUIRED HEADERS
//-----------------------------------------------------------------------------

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

//-----------------------------------------------------------------------------
// 		INTERFACE DEFINES/TYPES
//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------
// 		INTERFACE DATA STRUCTURES
//-----------------------------------------------------------------------------

typedef struct _free_block_hdr free_block_hdr;

// the data structure represents a generic heap arena
struct __heap_descriptor {
	
	void* 			  state;		  // ptr to internal state
	uintptr_t         start;          // start address of the heap
	uintptr_t         end;            // end address of the heap
	uint32_t          max_size;       // maximum size of the heap
	uint8_t           is_supervisor;  // if the heap is supervisor only
	uint8_t           is_readonly;    // if the heap is read-only

};

typedef struct __heap_descriptor heap_t;

//-----------------------------------------------------------------------------
// 		INTERFACE FUNCTION PROTOTYPES
//-----------------------------------------------------------------------------



// ===== kernel heap (buddy allocator) api =====

// init the heap in [start, start+size).
// we also take max_size (usually same as size), and the flags that describe this heap.
// this will map the region using vmm_alloc_region() and prepare internal free lists.
void kheap_init(heap_t* heap,
                void*   start,
                size_t  size,
                size_t  max_size,
                bool    is_supervisor,
                bool    is_readonly);

// classic malloc/free/realloc, but for the kernel heap object you pass in
void*  kmalloc (heap_t* heap, size_t size);
void   kfree   (heap_t* heap, void* ptr);
void*  krealloc(heap_t* heap, void* ptr, size_t new_size);

// print some stats (counts per order, etc.). safe to call anytime.
void   kheap_stats(heap_t* heap);


heap_t* get_kernel_heap(void);




// ===== internal notes =====
// the heap->state is an opaque pointer that kheap.c fills with our internal buddy state.
// users of the heap don’t need to know what’s inside, they just keep heap_t and pass it around.


//*****************************************************************************
//**
//** 	END _[filename]
//**
//*****************************************************************************

#endif // !_KHEAP_H