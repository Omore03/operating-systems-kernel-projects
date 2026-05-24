// mm/kmm.c
// -----------------------------------------------------------------------------
// KERNEL PHYSICAL MEMORY MANAGER (KMM)
// -----------------------------------------------------------------------------
//  • Tracks all physical memory in the system using a bitmap
//  • Each bit represents one 4 KB physical frame
//      - bit = 1   frame in use/reserved
//      - bit = 0  frame free
//  • Provides allocation and freeing of physical frames
//  • Works below paging: deals with PHYSICAL memory only
// -----------------------------------------------------------------------------
//  Author : Ammar’s OS (simplified + documented version)
//  Note   : Functionality identical to original version.
// -----------------------------------------------------------------------------

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include <mm/kmm.h>
#include <mem.h>  // for PHYS_TO_VIRT(), VIRT_TO_PHYS(), MEM_SIZE_LOC, etc.

// -------------------------------------------------------------
//  Constants and layout
// -------------------------------------------------------------
#define FRAME_SIZE          _KMM_BLOCK_SIZE     // 4 KB per frame
#define LOWMEM_RESERVED_SZ  0x00100000u         // 1 MB reserved for BIOS/DMA

// Kernel start/end given by linker (virtual addresses)
extern char kernel_start[];
extern char kernel_end[];

// -------------------------------------------------------------
//  Global bitmap metadata
// -------------------------------------------------------------
static uint8_t*  bitmap_virt = NULL;   // virtual address of bitmap region
static uintptr_t bitmap_phys = 0;      // physical address of bitmap
static uint32_t  bitmap_bytes = 0;     // bitmap size in bytes

static uint32_t total_frames = 0;      // total physical frames in system
static uint32_t used_frames  = 0;      // number of frames currently marked used
static bool     initialized  = false;  // lazy-init safeguard

// -------------------------------------------------------------
//  Inline helpers
// -------------------------------------------------------------
static inline void ensure_init(void) 
{ 
    if (!initialized) kmm_init(); 
}

static inline void bit_set(uint32_t i)   
{ 
    bitmap_virt[i >> 3] |=  (1u << (i & 7)); 

}
static inline void bit_clear(uint32_t i) 
{
    bitmap_virt[i >> 3] &= ~(1u << (i & 7)); 

}

static inline int  bit_test(uint32_t i)  
{ 
    return (bitmap_virt[i >> 3] >> (i & 7)) & 1u; 
}

static inline uint64_t align_up  (uint64_t x, uint64_t a) 
{ 
    return (x + a - 1) & ~(a - 1); 

}

static inline uint64_t align_down(uint64_t x, uint64_t a) 
{ 
    return x & ~(a - 1); 
}

// -------------------------------------------------------------
//  Access BIOS-provided memory maps (E801/E820 tables)
// -------------------------------------------------------------
typedef e801_memsize_t e801_t;
typedef e820_entry_t   e820_t;

static inline volatile e801_t* get_e801(void)         
{ 
    return (volatile e801_t*)MEM_SIZE_LOC; 
}

static inline volatile e820_t* get_e820_entries(void) 
{ 
    return (volatile e820_t*)MEM_MAP_LOC; 
}

static inline uint32_t get_e820_count(void)           
{ 
    return *(volatile uint32_t*)MEM_MAP_ENTRY_COUNT_LOC; 
}




// -------------------------------------------------------------
//  get_max_usable_addr() — highest usable RAM address
// -------------------------------------------------------------
//  Scan the BIOS E820 memory map for all regions of type = 1 (usable RAM)
//  and returns the maximum usable physical address.
static uint64_t get_max_usable_addr(void) 
{
    volatile const e820_t* map = get_e820_entries();
    uint32_t count = get_e820_count();
    uint64_t max = 0;

    for (uint32_t i = 0; i < count; i++) 
    {
        uint64_t base   = ((uint64_t)map[i].baseHigh   << 32) | map[i].baseLow;
        uint64_t length = ((uint64_t)map[i].lengthHigh << 32) | map[i].lengthLow;
        uint64_t end    = base + length;

        if (map[i].type == 1 && end > max)   // type 1 = usable RAM
            max = end;
    }
    return max;
}

// -------------------------------------------------------------
//  mark_region() — mark physical range as used/free in bitmap
// -------------------------------------------------------------
//  base  : physical start address
//  size  : range length in bytes
//  reserve = true    mark as used
//  reserve = false   mark as free
static void mark_region(uint64_t base, uint64_t size, bool reserve) 
{
    uint64_t start = align_down(base, FRAME_SIZE);
    uint64_t end   = align_up(base + size, FRAME_SIZE);

    // iterate through all 4 KB frames in region
    for (uint64_t p = start; p < end; p += FRAME_SIZE) 
    {
        uint32_t frame = (uint32_t)(p / FRAME_SIZE);
        if (frame >= total_frames) break;

        if (reserve) {
            if (!bit_test(frame)) 
            { 
                bit_set(frame); used_frames++; 
            }
        } 

        else 
        {
            if (bit_test(frame))  
            { 
                bit_clear(frame); used_frames--; 
            }
        }
    }
}

// -------------------------------------------------------------
//  kmm_init() — initialize the physical memory manager
// -------------------------------------------------------------
//  determine total RAM from E820 map, place and clear bitmap, mark all memory used, then unmark usable regions, reserve low 1 MB, kernel image, and bitmap itself
// -------------------------------------------------------------

// --- add below the other inline helpers in mm/kmm.c ---
static inline uintptr_t _kmm_read_cr3(void) {
    uintptr_t cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    return cr3;
}

void kmm_init(void) 
{
    // remove?
    if (initialized) 
    {
        // reset bookkeeping only
        used_frames = 0;
        memset(bitmap_virt, 0, bitmap_bytes);
        //initialized = false;
    }


    // 1. detect total RAM ---
    uint64_t total_bytes = get_max_usable_addr();
    if (total_bytes == 0) 
    {
        total_bytes = 16ull * 1024ull * 1024ull; // fallback 16 MB
    }

    total_bytes  = align_down(total_bytes, FRAME_SIZE);
    total_frames = (uint32_t)(total_bytes / FRAME_SIZE);

    // 2. choose bitmap placement right after kernel image ---
    uintptr_t kernel_start_phys = (uintptr_t)VIRT_TO_PHYS(kernel_start);
    uintptr_t kernel_end_phys   = (uintptr_t)VIRT_TO_PHYS(kernel_end);

    uint64_t bits_needed = ((uint64_t)total_frames + 7) / 8;
    bitmap_bytes = (uint32_t)align_up(bits_needed, FRAME_SIZE);
    bitmap_phys  = align_up(kernel_end_phys, FRAME_SIZE);
    bitmap_virt  = (uint8_t*)PHYS_TO_VIRT(bitmap_phys);

    // 3. mark all used, then unmark usable RAM ---
    memset(bitmap_virt, 0xFF, bitmap_bytes);   // everything used
    used_frames = total_frames;

    volatile const e820_t* map = get_e820_entries();
    uint32_t count = get_e820_count();

    for (uint32_t i = 0; i < count; i++) 
    {
        if (map[i].type != 1) continue;       // skip non-usable
        uint64_t base   = ((uint64_t)map[i].baseHigh   << 32) | map[i].baseLow;
        uint64_t length = ((uint64_t)map[i].lengthHigh << 32) | map[i].lengthLow;
        mark_region(base, length, false);     // mark as free
    }

    // 4. reserve critical regions ---
    mark_region(0, LOWMEM_RESERVED_SZ, true);                         // BIOS + DMA
    mark_region(kernel_start_phys, kernel_end_phys - kernel_start_phys, true); // kernel
    mark_region(bitmap_phys, bitmap_bytes, true);                     // bitmap itself

    initialized = true;


    // remove?
    uintptr_t cur_cr3 = _kmm_read_cr3();
    if (cur_cr3) {
        // the page directory is exactly one page
        mark_region(cur_cr3, FRAME_SIZE, true);
    }
}



// manually reserve or free a range (used in tests)
void kmm_setup_memory_region(uint32_t base, uint32_t size, bool is_reserved) 
{
    ensure_init();
    mark_region(base, size, is_reserved);
}

// allocate one free 4 KB physical frame (returns physical addr)
void* kmm_frame_alloc(void) 
{
    ensure_init();
    // first-fit scan; skip frame 0 to avoid null mapping
    for (uint32_t f = 1; f < total_frames; f++) 
    {
        if (!bit_test(f)) 
        {
            bit_set(f);
            used_frames++;
            return (void*)((uintptr_t)f * FRAME_SIZE);
        }
    }
    return NULL;  // out of memory
}

// free a frame given its physical address
void kmm_frame_free(void* phys_addr) 
{
    ensure_init();
    uintptr_t pa = (uintptr_t)phys_addr;
    if (pa == 0 || pa % FRAME_SIZE) return;   // invalid/misaligned
    uint32_t f = (uint32_t)(pa / FRAME_SIZE);
    if (f >= total_frames || !bit_test(f)) return;
    bit_clear(f);
    used_frames--;
}

// getters for diagnostics/tests
uint32_t kmm_get_total_frames(void) 
{ 
    ensure_init(); 
    return total_frames; 
}

uint32_t kmm_get_used_frames (void) 
{ 
    ensure_init(); 
    return used_frames;  
}
