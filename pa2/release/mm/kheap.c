// big picture:
// - heap memory is a power-of-two sized arena
// - we keep multiple free lists, one per "order" (32B, 64B, 128B, ..., up to heap size)
// - kmalloc rounds (requested + header) up to a power of two and splits bigger blocks down
// - kfree combines with its buddy if the buddy is also free, bubbling up orders
// - krealloc does the usual: same block if it already fits, else alloc-copy-free
// - kheap_init sets up the arena and initializes the free lists
// - kheap_stats prints out current free list status for debugging


#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
// #include <stdio.h>    // for printf() debugging
#include <init/tty.h>
#include <stdio.h>
#include <stdarg.h>

#include <mm/kheap.h>
#include <mm/vmm.h>
#include <mm/pte.h>   // for PTE flags
#include <mem.h>      // PHYSMAP_BASE etc.


// ===== config knobs =====
// min block = 32 bytes (good for tiny allocations but you can bump to 64 if you prefer)
#define HEAP_MIN_BLOCK      32u  // smallest allocatable block size
#define HEAP_MIN_ORDER      5u   // 2^5 = 32
#define HEAP_MAX_ORDERS     32u  // upper bound on how many orders we can hold

// header we stash in front of every allocated block to know its order + validate frees
typedef struct 
{
    uint32_t magic;   // simple tag to sanity-check frees
    uint8_t  order;   // which order this block was allocated from
    uint8_t  pad[3];  // keep it 8 bytes total (nice for alignment)
} alloc_hdr_t;

#define ALLOC_HDR_MAGIC  0xC0FFEEADu


static void kprintf(const char* fmt, ...);




// header used when a block is free: it’s just a doubly-linked list node + order
typedef struct _free_block_hdr 
{
    struct _free_block_hdr* prev;
    struct _free_block_hdr* next;
    uint8_t                  order; // which free list this belongs to
} free_block_hdr;

// internal state that heap->state points to
typedef struct 
{
    uintptr_t base;              // start of the heap (aligned)
    size_t    size;              // usable size (aligned)
    uint8_t   min_order;         // usually 5 for 32B
    uint8_t   max_order;         // depends on arena size
    free_block_hdr* free_lists[HEAP_MAX_ORDERS]; // one list per order
} buddy_state_t;


static heap_t g_kernel_heap;
heap_t* get_kernel_heap(void) { return &g_kernel_heap; }

// ----- small helpers -----

static inline size_t order_to_size(uint8_t order) { return (size_t)1u << order; }

static inline uintptr_t align_up_uintptr(uintptr_t x, size_t a) 
{
    return (x + a - 1) & ~(a - 1);
}

static inline uintptr_t align_down_uintptr(uintptr_t x, size_t a) 
{
    return x & ~(a - 1);
}

// next power-of-two >= x (returns order, not the size). if x is already pow2, returns that order.
static uint8_t size_to_order(size_t x) 
{
    // make sure we can at least fit the minimum block
    if (x <= HEAP_MIN_BLOCK) return HEAP_MIN_ORDER;
    // find ceil(log2(x))
    uint8_t order = 0;
    size_t v = x - 1;
    while (v) { v >>= 1; order++; }
    if (order < HEAP_MIN_ORDER) order = HEAP_MIN_ORDER;
    return order;
}

// push a block into a free list (front insert)
static void freelist_push(buddy_state_t* st, free_block_hdr* blk) 
{
    uint8_t o = blk->order;
    blk->prev = NULL;
    blk->next = st->free_lists[o];
    if (blk->next) blk->next->prev = blk;
    st->free_lists[o] = blk;
}

// remove a specific block from free list
static void freelist_remove(buddy_state_t* st, free_block_hdr* blk) 
{
    (void)st; // not needed, but consistent signature
    if (blk->prev) blk->prev->next = blk->next;
    if (blk->next) blk->next->prev = blk->prev;
    blk->prev = blk->next = NULL;
}

// pop a block from the head of a given order list
static free_block_hdr* freelist_pop(buddy_state_t* st, uint8_t order) 
{
    free_block_hdr* head = st->free_lists[order];
    if (!head) return NULL;
    st->free_lists[order] = head->next;
    if (st->free_lists[order]) st->free_lists[order]->prev = NULL;
    head->next = head->prev = NULL;
    return head;
}

// check if a raw pointer lives inside the arena
static bool ptr_in_heap(buddy_state_t* st, uintptr_t p) 
{
    return p >= st->base && p < (st->base + st->size);
}

// compute buddy address: same order, flip the order’s bit
static uintptr_t buddy_of(uintptr_t block_addr, uintptr_t base, uint8_t order) 
{
    size_t sz = order_to_size(order);
    uintptr_t offset = block_addr - base;
    offset ^= (uintptr_t)sz; // flip that bit to jump to buddy
    return base + offset;
}

// ----- split / merge -----

// take a block of larger order and split it down until it becomes target_order.
// we return the block pointer (as free_block_hdr*) that is the final left-half.
// the right-halves get pushed into the free list as we go.
static free_block_hdr* split_down(buddy_state_t* st, free_block_hdr* blk, uint8_t from_order, uint8_t target_order) 
{
    free_block_hdr* cur = blk;
    for (uint8_t o = from_order; o > target_order; --o) 
    {
        // we split into two halves of size 2^(o-1)
        size_t half = order_to_size(o - 1);
        uintptr_t cur_addr = (uintptr_t)cur;
        // left half: at cur_addr
        // right half: at cur_addr + half
        free_block_hdr* right = (free_block_hdr*)(cur_addr + half);
        // set orders for both halves
        cur->order   = (uint8_t)(o - 1);
        right->order = (uint8_t)(o - 1);
        right->prev = right->next = NULL;

        // push the right buddy into its free list
        freelist_push(st, right);

        // loop continues with the left half (cur stays at same address, smaller order)
    }
    // cur is already at the address of the left half, with the target order stored above.
    // but the loop didn’t write the last order when from_order == target_order initially,
    // so set it to be safe.
    cur->order = target_order;
    cur->prev = cur->next = NULL;
    return cur;
}

// try to combine a free block upward while its buddy is also free.
// returns the final merged block (as free_block_hdr*) and its order via *out_order.
static free_block_hdr* combine_up(buddy_state_t* st, free_block_hdr* blk, uint8_t* out_order) 
{
    uintptr_t base = st->base;
    uint8_t order = blk->order;
    uintptr_t cur_addr = (uintptr_t)blk;

    // we climb until either we reach max_order or buddy is not free
    while (order < st->max_order) {
        uintptr_t bud_addr = buddy_of(cur_addr, base, order);

        // buddy must be inside the heap or else no merge
        if (!ptr_in_heap(st, bud_addr)) break;

        // look for the buddy in the free list of this order
        bool found = false;
        free_block_hdr* it = st->free_lists[order];
        while (it) 
        {  // iterates over all free blocks of this order to see if buddy is present
            if ((uintptr_t)it == bud_addr) 
            { 
                found = true; break; 
            }
            it = it->next;
        }
        if (!found) break; // buddy allocated -> stop merging

        // remove the buddy from free list so we can merge
        freelist_remove(st, it);

        // merged address = min(cur_addr, bud_addr)
        uintptr_t merged = (cur_addr < bud_addr) ? cur_addr : bud_addr;
        cur_addr = merged;
        order += 1; // merged is now the next order up
    }

    *out_order = order;
    free_block_hdr* merged_blk = (free_block_hdr*)cur_addr;
    merged_blk->order = order;
    merged_blk->prev = merged_blk->next = NULL;
    return merged_blk;
}

// ----- public api -----
static bool heap_initialized = false;
void kheap_init(heap_t* heap, void* start, size_t size, size_t max_size, bool is_supervisor, bool is_readonly)
{
    // remove?
    if (heap_initialized) {
        // Reset heap metadata (not the actual memory region)
        memset(heap, 0, sizeof(*heap));
    }
    heap_initialized = true;


    // sanity checks
    if (!heap || !start || size == 0) return;

    // Safe re-init (clear heap descriptor only, not full memory)
    memset(heap, 0, sizeof(*heap));


    // map the virtual region so we can actually use it
    // we map as kernel-writable for simplicity (adjust flags if your lab wants stricter perms)
    pagedir_t* kdir = vmm_get_kerneldir();
    vmm_free_region(kdir, start, size);
    vmm_alloc_region(kdir, start, size, PTE_PRESENT | PTE_WRITABLE);

    // align base/size to min block size so buddy math works cleanly
    uintptr_t base_aligned = align_up_uintptr((uintptr_t)start, HEAP_MIN_BLOCK);
    uintptr_t end          = (uintptr_t)start + size;
    uintptr_t end_aligned  = align_down_uintptr(end, HEAP_MIN_BLOCK);
    size_t    usable       = (end_aligned > base_aligned) ? (size_t)(end_aligned - base_aligned) : 0;
    if (usable == 0) return;

    // figure out max_order such that 2^max_order <= usable
    // we’ll keep the largest full power-of-two that fits inside usable
    uint8_t max_order = 0;
    size_t  tmp = usable;
    while ((tmp >> 1) >= HEAP_MIN_BLOCK) 
    { 
        tmp >>= 1; max_order++; 
    
    }

    max_order += HEAP_MIN_ORDER; // shift up by the min order baseline

    if (max_order >= HEAP_MAX_ORDERS) max_order = HEAP_MAX_ORDERS - 1;

    // allocate internal state in the same heap memory (super cheap).
    // we’ll steal the first minimum block for state to avoid requiring kmm.
    // (tradeoff iss one min-block less capacity)
    size_t state_bytes = sizeof(buddy_state_t);
    size_t steal       = align_up_uintptr(state_bytes, HEAP_MIN_BLOCK);
    if (usable <= steal) return;

    buddy_state_t* st = (buddy_state_t*)base_aligned;
    memset(st, 0, sizeof(*st));

    uintptr_t arena_base = base_aligned + steal;
    size_t    arena_size = usable - steal;

    memset((void*)arena_base, 0, arena_size);

    // update heap descriptor
    heap->state        = st;
    heap->start        = arena_base;
    heap->end          = arena_base + arena_size;
    heap->max_size     = (uint32_t)max_size;
    heap->is_supervisor= is_supervisor ? 1 : 0;
    heap->is_readonly  = is_readonly   ? 1 : 0;

    st->base      = arena_base;
    st->size      = arena_size;
    st->min_order = HEAP_MIN_ORDER;

    // recompute max_order for the arena (post-steal)
    // floor(log2(arena_size))
    size_t asz = arena_size;
    uint8_t m = 0;
    while ((asz >> 1) >= HEAP_MIN_BLOCK) { asz >>= 1; m++; }
    st->max_order = (uint8_t)(HEAP_MIN_ORDER + m);

    if (st->max_order >= HEAP_MAX_ORDERS) st->max_order = HEAP_MAX_ORDERS - 1;

    // zero all free lists
    for (uint8_t o = 0; o < HEAP_MAX_ORDERS; ++o) st->free_lists[o] = NULL;

    // start with one big free block that covers the whole arena at the top order,
    // then we’ll descend (by splitting) until the sum exactly covers the arena.
    // to keep this simple, we just push the single top block and let allocations split.
    free_block_hdr* big = (free_block_hdr*)arena_base;
    big->order = st->max_order;
    big->prev = big->next = NULL;
    st->free_lists[st->max_order] = big;

    // heap is ready foir allocations now
}

static void* alloc_from_heap(buddy_state_t* st, size_t want_bytes) 
{
    // include header so free() knows the order later
    size_t total = want_bytes + sizeof(alloc_hdr_t);

    // compute the order we actually need (power of two)
    uint8_t want_order = size_to_order(total);

    // find the first non-empty free list at want_order or above
    uint8_t found_order = 255;
    for (uint8_t o = want_order; o <= st->max_order; ++o) 
    { // iterates over orders from small to big to find any available block
        if (st->free_lists[o]) 
        { 
            found_order = o; break; 
        }
    }
    if (found_order == 255) return NULL; // out of memory

    // pop one block at found_order
    free_block_hdr* blk = freelist_pop(st, found_order);
    if (!blk) return NULL; // should not happen, just extra safety

    // if it's bigger than we need, split it down and return the left half
    if (found_order > want_order) {
        blk = split_down(st, blk, found_order, want_order);
    } else {
        blk->order = want_order;
    }

    // mark allocation header at the start of this block and hand back payload
    alloc_hdr_t* hdr = (alloc_hdr_t*)blk;
    hdr->magic = ALLOC_HDR_MAGIC;
    hdr->order = want_order;

    void* user_ptr = (void*)((uintptr_t)hdr + sizeof(alloc_hdr_t));
    return user_ptr;
}

void* kmalloc(heap_t* heap, size_t size) {
    if (!heap || !heap->state || size == 0) return NULL;
    buddy_state_t* st = (buddy_state_t*)heap->state;

    // quick bounds check: if request is absurd (way bigger than heap), bail
    if (size > st->size) return NULL;

    return alloc_from_heap(st, size);
}

static void free_into_heap(buddy_state_t* st, void* ptr) {
    if (!ptr) return;

    // move back to header and check magic
    alloc_hdr_t* hdr = (alloc_hdr_t*)((uintptr_t)ptr - sizeof(alloc_hdr_t));
    if (hdr->magic != ALLOC_HDR_MAGIC) return;  // invalid free or double free, do nothing

    uint8_t order = hdr->order;

    // compute the start of the block
    uintptr_t block_addr = (uintptr_t)hdr;
    if (!ptr_in_heap(st, block_addr)) return;

    // treat it as a free block now
    free_block_hdr* blk = (free_block_hdr*)block_addr;
    blk->order = order;
    blk->prev = blk->next = NULL;

    // try to combine upward while we can
    uint8_t merged_order = order;
    free_block_hdr* merged = combine_up(st, blk, &merged_order);

    // push the final merged block into its free list
    freelist_push(st, merged);
}

void kfree(heap_t* heap, void* ptr) {
    if (!heap || !heap->state || !ptr) return;
    free_into_heap((buddy_state_t*)heap->state, ptr);
}

void* krealloc(heap_t* heap, void* ptr, size_t new_size) {
    if (!heap || !heap->state) return NULL;

    // realloc(NULL, n) -> malloc(n)
    if (ptr == NULL) return kmalloc(heap, new_size);

    // realloc(p, 0) -> free(p), return NULL
    if (new_size == 0) { kfree(heap, ptr); return NULL; }

    buddy_state_t* st = (buddy_state_t*)heap->state;

    // find current block’s usable size from its order
    alloc_hdr_t* hdr = (alloc_hdr_t*)((uintptr_t)ptr - sizeof(alloc_hdr_t));
    if (hdr->magic != ALLOC_HDR_MAGIC) {
        // invalid pointer, don't touch it; just return NULL as a safe failure
        return NULL;
    }
    size_t old_order_size = order_to_size(hdr->order);
    size_t old_payload    = old_order_size - sizeof(alloc_hdr_t);

    // if it already fits, keep same block
    if (new_size <= old_payload) return ptr;

    // need a bigger block
    void* new_ptr = kmalloc(heap, new_size);
    if (!new_ptr) return NULL;

    // copy the smaller of old/new and free the old
    size_t to_copy = (old_payload < new_size) ? old_payload : new_size;
    memcpy(new_ptr, ptr, to_copy);
    kfree(heap, ptr);
    return new_ptr;
}

void kheap_stats(heap_t* heap) {
    if (!heap || !heap->state)
        return;

    buddy_state_t* st = (buddy_state_t*)heap->state;

    kprintf("\n=== Kernel Heap Stats ===\n");
    kprintf("Heap base:  0x%08x\n", (unsigned)st->base);
    kprintf("Heap end:   0x%08x\n", (unsigned)(st->base + st->size));
    kprintf("Total size: %u bytes\n", (unsigned)st->size);
    kprintf("Min order:  %u\n", st->min_order);
    kprintf("Max order:  %u\n\n", st->max_order);

    for (uint8_t o = st->min_order; o <= st->max_order; ++o) {
        unsigned count = 0;
        for (free_block_hdr* it = st->free_lists[o]; it; it = it->next)
            count++;

        kprintf("  order %2u (size %6u): %u free blocks\n",
                o, (unsigned)order_to_size(o), count);
    }

    kprintf("=========================\n");
}






// had to wrap the standard methods to use kheap internally cos testcases are annoying and use malloc/free/realloc directly

#include <mm/kheap.h>

void* malloc(size_t size) {
    return kmalloc(get_kernel_heap(), size);
}

void free(void* ptr) {
    kfree(get_kernel_heap(), ptr);
}

void* realloc(void* ptr, size_t new_size) {
    return krealloc(get_kernel_heap(), ptr, new_size);
}






static void kprintf(const char* fmt, ...) {
    char buffer[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);  // works with your libc
    va_end(args);
    terminal_writestring(buffer);  // prints directly to VGA console
}


