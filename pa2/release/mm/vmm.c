// mm/vmm.c
// -----------------------------------------------------------------------------
// Virtual Memory Manager (VMM)
// -----------------------------------------------------------------------------
// This file implements the paging mechanism of the operating system.
// It manages mapping between virtual and physical memory using a two-level
// page table structure (page directories and page tables).
//
// Responsibilities:
//  - Initialize paging and map the kernel
//  - Create/switch page directories
//  - Map/unmap pages and regions
//  - Allocate/free physical frames
//  - Handle page faults
//  - Clone address spaces for process creation
// -----------------------------------------------------------------------------

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include <mm/vmm.h>
#include <mm/pde.h>
#include <mm/pte.h>
#include <mm/kmm.h>
#include <mem.h>
#include <interrupts.h>

// -----------------------------------------------------------------------------
// Linker symbols defined in kernel_high.lds
// These mark the start and end of the kernel in memory (virtual addresses).
// -----------------------------------------------------------------------------
extern char kernel_start[];
extern char kernel_end[];

// -----------------------------------------------------------------------------
// Kernel's main page directory pointers
//  - kernel_directory_virtual : the virtual address (used by kernel code)
//  - kernel_directory_physical: the physical address (used by CR3 register)
// -----------------------------------------------------------------------------
static pagedir_t* kernel_directory_virtual = NULL;
static uintptr_t  kernel_directory_physical = 0;

// -----------------------------------------------------------------------------
// Helpers for address translation and alignment
// -----------------------------------------------------------------------------
#define PAGE_DIRECTORY_INDEX(address) (((uintptr_t)(address) >> 22) & 0x3FF)
#define PAGE_TABLE_INDEX(address)     (((uintptr_t)(address) >> 12) & 0x3FF)

#define PAGE_ALIGN_DOWN(x)  ((uintptr_t)(x) & ~(VMM_PAGE_SIZE - 1))
#define PAGE_ALIGN_UP(x)    (((uintptr_t)(x) + VMM_PAGE_SIZE - 1) & ~(VMM_PAGE_SIZE - 1))

// -----------------------------------------------------------------------------
// CPU Register Access Helpers
// -----------------------------------------------------------------------------
// read_cr2(): reads the address that caused a page fault
// read_cr3(): reads the current page directory’s physical address
// write_cr3(): loads a new page directory (switch address space)
// flush_tlb_entry(): invalidates one specific TLB entry
// -----------------------------------------------------------------------------
static inline uintptr_t read_cr2(void) 
{
    uintptr_t cr2;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    return cr2;
}

static inline uintptr_t read_cr3(void) 
{
    uintptr_t cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    return cr3;
}

static inline void write_cr3(uintptr_t physical_address) 
{
    __asm__ volatile("mov %0, %%cr3" :: "r"(physical_address) : "memory");
}

static inline void flush_tlb_entry(void* virtual_address) 
{
    __asm__ volatile("invlpg (%0)" :: "r"(virtual_address) : "memory");
}

// -----------------------------------------------------------------------------
// Internal Helper Functions
// -----------------------------------------------------------------------------

// ensure_page_table_exists()
// --------------------------
// Ensures that a page table exists for the given virtual address.
// If it doesn't, it allocates a new 4KB page for it, clears it, and
// updates the page directory to include it.
static pagetable_t* ensure_page_table_exists(pagedir_t* page_directory, uintptr_t virtual_address, uint32_t flags) 
{
    uint32_t directory_index = PAGE_DIRECTORY_INDEX(virtual_address);
    pde_t directory_entry = page_directory->table[directory_index];

    // If a page table already exists, return its virtual address.
    if (directory_entry & PDE_PRESENT)
        return (pagetable_t*)PHYS_TO_VIRT(directory_entry & PDE_FRAME_MASK);

    // Otherwise, allocate a new physical frame for this page table.
    void* page_table_physical = kmm_frame_alloc();
    if (!page_table_physical) return NULL;

    // Convert the new frame’s physical address to virtual using the physmap.
    pagetable_t* page_table_virtual = (pagetable_t*)PHYS_TO_VIRT((uintptr_t)page_table_physical);
    memset(page_table_virtual, 0, sizeof(pagetable_t));

    // Update the page directory entry (store the physical address + flags)
    page_directory->table[directory_index] = (pde_t)((uintptr_t)page_table_physical | PDE_PRESENT | flags);
    return page_table_virtual;
}

// get_pte_pointer()
// -----------------
// Given a virtual address, returns a pointer to its Page Table Entry (PTE)
// if both the directory and table are present. Returns NULL otherwise.
static pte_t* get_pte_pointer(pagedir_t* page_directory, uintptr_t virtual_address) 
{
    pde_t directory_entry = page_directory->table[PAGE_DIRECTORY_INDEX(virtual_address)];
    if (!(directory_entry & PDE_PRESENT)) 
    {
        return NULL;
    }

    pagetable_t* page_table = (pagetable_t*)PHYS_TO_VIRT(directory_entry & PDE_FRAME_MASK);

    return &page_table->table[PAGE_TABLE_INDEX(virtual_address)];
}

// map_single_page_internal()
// --------------------------
// Maps one single 4KB page by writing the physical frame address and flags
// into the correct Page Table Entry.
static void map_single_page_internal(pagedir_t* page_directory, uintptr_t virtual_address, uintptr_t physical_address, uint32_t flags) 
{
    pagetable_t* page_table = ensure_page_table_exists(page_directory, virtual_address, PDE_WRITABLE);
    if (!page_table)
    {
        return;
    }
    page_table->table[PAGE_TABLE_INDEX(virtual_address)] = (pte_t)((physical_address & PTE_FRAME_MASK) | PTE_PRESENT | flags);
}

// map_address_range()
// -------------------
// Maps a range of addresses page-by-page. This function iterates through
// each 4KB page in the range and calls map_single_page_internal() to map it.
// Used for identity mapping, kernel region mapping, and physmap setup.
static void map_address_range(pagedir_t* page_directory, uintptr_t virtual_start, uintptr_t physical_start, size_t size, uint32_t flags) 
{
    uintptr_t virtual_address = PAGE_ALIGN_DOWN(virtual_start);
    uintptr_t physical_address = PAGE_ALIGN_DOWN(physical_start);
    uintptr_t virtual_end = PAGE_ALIGN_UP(virtual_start + size);

    // iterate through each 4KB page in the given address range.
    // map each page to its corresponding physical frame.
    for (; virtual_address < virtual_end; virtual_address += VMM_PAGE_SIZE, physical_address += VMM_PAGE_SIZE)
        {
            map_single_page_internal(page_directory, virtual_address, physical_address, flags);
        }
}

// create_page_directory()
// -----------------------
// Allocates and clears a new page directory.
// Returns its virtual address and optionally its physical address.
static pagedir_t* create_page_directory(uintptr_t* physical_out) 
{
    void* page_directory_physical = kmm_frame_alloc();
    if (!page_directory_physical) return NULL;

    pagedir_t* page_directory_virtual = (pagedir_t*)PHYS_TO_VIRT((uintptr_t)page_directory_physical);
    memset(page_directory_virtual, 0, sizeof(pagedir_t));

    if (physical_out) 
    {
        *physical_out = (uintptr_t)page_directory_physical;
    }
    return page_directory_virtual;
}

// -----------------------------------------------------------------------------
// Public API Implementation
// -----------------------------------------------------------------------------

pagedir_t* vmm_get_kerneldir(void) 
{
    return kernel_directory_virtual;
}

pagedir_t* vmm_get_current_pagedir(void) 
{
    uintptr_t current_physical = read_cr3();
    if (!current_physical) 
    {
        return NULL;
    }

    return (pagedir_t*)PHYS_TO_VIRT(current_physical);
}

pagedir_t* vmm_create_address_space(void) 
{
    return create_page_directory(NULL);
}

bool vmm_switch_pagedir(pagedir_t* new_directory) 
{
    if (!new_directory) 
    {
        return false;
    }
    write_cr3((uintptr_t)VIRT_TO_PHYS(new_directory)); // CR3 needs physical address
    return true;
}

void vmm_create_pt(pagedir_t* page_directory, void* virtual_address, uint32_t flags) 
{
    if (page_directory && virtual_address)
        {
            ensure_page_table_exists(page_directory, (uintptr_t)virtual_address, flags);
        }
}

void vmm_map_page(pagedir_t* page_directory, void* virtual_address, void* physical_address, uint32_t flags) 
{
    if (page_directory && virtual_address && physical_address)
        {
            map_single_page_internal(page_directory, (uintptr_t)virtual_address, (uintptr_t)physical_address, flags);
        }
}

void* vmm_get_phys_frame(pagedir_t* page_directory, void* virtual_address) 
{
    if (!page_directory || !virtual_address) 
    {
        return NULL;
    }

    pte_t* page_table_entry = get_pte_pointer(page_directory, (uintptr_t)virtual_address);

    if (!page_table_entry || !(*page_table_entry & PTE_PRESENT)) 
    {
        return NULL;
    }

    return (void*)(uintptr_t)(*page_table_entry & PTE_FRAME_MASK);
}

// -----------------------------------------------------------------------------
// Page Fault Handler
// -----------------------------------------------------------------------------
// Handles CPU interrupt 14 (page fault). Reads CR2 (fault address) and error code.

void _vmm_page_fault_handler(interrupt_context_t* context)
{
    uintptr_t fault_address = read_cr2();

    uint32_t error_code = context ? context->err_code : 0;

    int present_bit = error_code & 1;
    int write_bit   = (error_code >> 1) & 1;
    int user_bit    = (error_code >> 2) & 1;

   
}

// -----------------------------------------------------------------------------
// VMM Initialization (called once in kernel startup)
// -----------------------------------------------------------------------------

static bool vmm_initialized = false;

void vmm_init(void) 
{
    // remove?
    uintptr_t old_cr3 = read_cr3();

    if (vmm_initialized && kernel_directory_virtual) 
    {
        // Tear down old page tables (free only the PT frames, not the directory frame).
        for (int i = 0; i < 1024; i++) 
        {
            pde_t ent = kernel_directory_virtual->table[i];
            if (ent & PDE_PRESENT) {
                void* pt_phys = (void*)(uintptr_t)(ent & PDE_FRAME_MASK);
                kmm_frame_free(pt_phys);
                kernel_directory_virtual->table[i] = 0;
            }
        }
        // Clear the PD in-place and keep using the same frame.
        memset(kernel_directory_virtual, 0, sizeof(pagedir_t));
        kernel_directory_physical = (uintptr_t)VIRT_TO_PHYS(kernel_directory_virtual);
    } else {
        // First run: allocate the page directory frame.
        kernel_directory_virtual = create_page_directory(&kernel_directory_physical);
        if (!kernel_directory_virtual) return;
        vmm_initialized = true;
    }


    register_interrupt_handler(14, _vmm_page_fault_handler);

    kernel_directory_virtual = create_page_directory(&kernel_directory_physical);
    if (!kernel_directory_virtual) 
    {
        return;
    }

    // 1. identity map first 1MB for hardware access
    map_address_range(kernel_directory_virtual, 0x0, 0x0, 0x100000, PTE_WRITABLE);

    // 2. map the kernel’s own code/data (virtual to physical)
    uintptr_t kernel_start_physical = (uintptr_t)VIRT_TO_PHYS(kernel_start);
    uintptr_t kernel_end_physical   = (uintptr_t)VIRT_TO_PHYS(kernel_end);
    map_address_range(kernel_directory_virtual,
                      (uintptr_t)kernel_start,
                      kernel_start_physical,
                      kernel_end_physical - kernel_start_physical,
                      PTE_WRITABLE);

    // 3. map all physical memory into the high "physmap" region.
    // iterate through each physical frame and maps it into high memory.
    // allows the kernel to access physical memory directly.
    uint32_t total_frames = kmm_get_total_frames();
    if (total_frames > 16384) total_frames = 16384;  // limit to 64MB for tests

    for (uint32_t frame_index = 0; frame_index < total_frames; frame_index++) 
    {
        uintptr_t physical_address = frame_index * VMM_PAGE_SIZE;
        uintptr_t virtual_address  = PHYSMAP_BASE + physical_address;
        map_single_page_internal(kernel_directory_virtual, virtual_address, physical_address, PTE_WRITABLE);
    }

    // 4. Enable paging by writing CR3 (reassert even if old value existed)
    write_cr3(kernel_directory_physical);



    // remove?
    if (old_cr3) {
        kmm_frame_free((void*)old_cr3);
    }
}

// -----------------------------------------------------------------------------
// Single Page Allocation and Freeing
// -----------------------------------------------------------------------------
int32_t vmm_page_alloc(pte_t* page_table_entry, uint32_t flags) 
{
    if (!page_table_entry) 
    {
        return -1;
    }

    if (*page_table_entry & PTE_PRESENT) 
    {
        return 0; // already allocated
    }


    void* frame_physical = kmm_frame_alloc();
    if (!frame_physical) 
    {
        return -1;
    }

    memset(PHYS_TO_VIRT((uintptr_t)frame_physical), 0, VMM_PAGE_SIZE);

    *page_table_entry = (pte_t)((uintptr_t)frame_physical | flags | PTE_PRESENT);

    return 0;
}

void vmm_page_free(pte_t* page_table_entry) 
{
    if (!page_table_entry || !(*page_table_entry & PTE_PRESENT)) 
    {
        return;
    }

    void* frame_physical = (void*)(uintptr_t)(*page_table_entry & PTE_FRAME_MASK);
    kmm_frame_free(frame_physical);
    *page_table_entry = 0;
}

// -----------------------------------------------------------------------------
// Region Allocation and Freeing
// -----------------------------------------------------------------------------
bool vmm_alloc_region(pagedir_t* page_directory, void* start_virtual, size_t size, uint32_t flags) 
{
    if (!page_directory || !start_virtual || !size) 
    {
        return false;
    }

    uintptr_t virtual_address = PAGE_ALIGN_DOWN(start_virtual);
    uintptr_t virtual_end = PAGE_ALIGN_UP((uintptr_t)start_virtual + size);

    // iterate through every 4KB page in the requested region.
    // allocate a frame for each virtual page in this region.
    for (; virtual_address < virtual_end; virtual_address += VMM_PAGE_SIZE) 
    {
        pagetable_t* page_table = ensure_page_table_exists(page_directory, virtual_address, PDE_WRITABLE);  // make sure page table exists
        if (!page_table) 
        {
            return false;
        }

        pte_t* page_table_entry = &page_table->table[PAGE_TABLE_INDEX(virtual_address)]; // get PTE pointer

        // allocate a physical frame if not already present
        if (!(*page_table_entry & PTE_PRESENT)) 
        {
            if (vmm_page_alloc(page_table_entry, flags) != 0)
                return false;
        }
    }
    return true;
}

bool vmm_free_region(pagedir_t* page_directory, void* start_virtual, size_t size) 
{
    if (!page_directory || !start_virtual || !size) return false;

    uintptr_t virtual_address = PAGE_ALIGN_DOWN(start_virtual);
    uintptr_t virtual_end = PAGE_ALIGN_UP((uintptr_t)start_virtual + size);

    // free every allocated page in the region.
    // iterate through each page, frees its frame, clears PTE, and flushes TLB.
    for (; virtual_address < virtual_end; virtual_address += VMM_PAGE_SIZE) 
    {
        pte_t* page_table_entry = get_pte_pointer(page_directory, virtual_address);

        if (page_table_entry && (*page_table_entry & PTE_PRESENT)) 
        {
            vmm_page_free(page_table_entry);
            flush_tlb_entry((void*)virtual_address);
        }
    }

    // iterate over every page table in the directory to find empty ones.
    // free any completely empty page tables to save memory.
    for (uint32_t directory_index = 0; directory_index < 1024; directory_index++) 
    {
        pde_t directory_entry = page_directory->table[directory_index]; // get PDE
        if (!(directory_entry & PDE_PRESENT)) continue;  // no page table present

        pagetable_t* page_table = (pagetable_t*)PHYS_TO_VIRT(directory_entry & PDE_FRAME_MASK); // get page table
        bool is_table_empty = true; // assume empty

        // iterate through all 1024 entries of the page table.
        // check if any page in this table is still present.
        for (int entry_index = 0; entry_index < 1024; entry_index++) 
        {
            if (page_table->table[entry_index] & PTE_PRESENT) 
            {
                is_table_empty = false;
                break;
            }
        }


        // outer loop iterates through page directories and for each directory entry, the inner loop iterates through its page table entries and checks if any page is still present.
        // if any page is found present, the table is not empty.    

        // if table is empty, free its physical frame and clear the PDE.
        if (is_table_empty) 
        {
            void* page_table_physical = (void*)(uintptr_t)(directory_entry & PDE_FRAME_MASK);
            kmm_frame_free(page_table_physical);
            page_directory->table[directory_index] = 0;
        }
    }

    return true;
}

// -----------------------------------------------------------------------------
// Cloning Helpers
// -----------------------------------------------------------------------------
pagetable_t* vmm_clone_pagetable(pagetable_t* source_page_table)
 {
    if (!source_page_table) 
    {
        return NULL;
    }

    void* new_page_table_physical = kmm_frame_alloc();

    if (!new_page_table_physical) 
    {
        return NULL;
    }

    pagetable_t* new_page_table_virtual = PHYS_TO_VIRT((uintptr_t)new_page_table_physical);
    memset(new_page_table_virtual, 0, sizeof(pagetable_t));

    // iterate through each of the 1024 entries in the page table.
    // for each mapped page, allocate a new frame and copy its contents.
    for (int entry_index = 0; entry_index < 1024; entry_index++) 
    {
        pte_t source_entry = source_page_table->table[entry_index];

        if (!(source_entry & PTE_PRESENT)) 
        {
            continue;
        }

        void* new_frame_physical = kmm_frame_alloc();
        if (!new_frame_physical) return NULL;

        memcpy(PHYS_TO_VIRT((uintptr_t)new_frame_physical),
               PHYS_TO_VIRT((uintptr_t)(source_entry & PTE_FRAME_MASK)),
               VMM_PAGE_SIZE);

        new_page_table_virtual->table[entry_index] = (pte_t)((uintptr_t)new_frame_physical | (source_entry & 0xFFF));
    }

    return new_page_table_virtual;
}

// vmm_clone_pagedir()
// -------------------
// Create a complete copy of the current page directory.
// Kernel mappings are shared (shallow copy).
// User mappings are deep copied (new physical frames).
pagedir_t* vmm_clone_pagedir(void) 
{
    pagedir_t* current_directory = vmm_get_current_pagedir();
    if (!current_directory || !kernel_directory_virtual) 
    {
        return NULL;
    }

    uintptr_t new_directory_physical;
    pagedir_t* new_directory_virtual = create_page_directory(&new_directory_physical);
    if (!new_directory_virtual) 
    {
        return NULL;
    }

    // iterate through each of the 1024 entries in the page directory.
    // duplicate all mappings, sharing kernel and cloning user memory.
    for (int directory_index = 0; directory_index < 1024; directory_index++) 
    {
        pde_t current_entry = current_directory->table[directory_index];
        if (!(current_entry & PDE_PRESENT)) continue;

        if (current_entry == kernel_directory_virtual->table[directory_index]) 
        {
            // Shared kernel mapping (same PDE)
            new_directory_virtual->table[directory_index] = current_entry;
        } 

        else 
        {
            // user mappings: deep copy the entire page table
            pagetable_t* source_page_table = PHYS_TO_VIRT(current_entry & PDE_FRAME_MASK);
            pagetable_t* cloned_page_table = vmm_clone_pagetable(source_page_table);
            if (!cloned_page_table) return NULL;

            new_directory_virtual->table[directory_index] = (pde_t)((uintptr_t)VIRT_TO_PHYS(cloned_page_table) | (current_entry & 0xFFF));
        }
    }

    return new_directory_virtual;
}
