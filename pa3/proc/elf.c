#include <proc/elf.h>

#include <mm/kheap.h>
#include <mm/pte.h>
#include <stdint.h>
#include <string.h>

#define LOG_MOD_NAME "ELF"
#define LOG_MOD_ENABLE 1
#include <log.h>

/**
 * Tiny close helper because the VFS implementation used in the assignment only
 * exposes open/read/write while the close hook is trivial.
 */
static void elf_close_file (file_t* file)
{
	if (!file) {
		return;
	}

	if (file->vnode_ptr && file->vnode_ptr->ops && file->vnode_ptr->ops->close) {
		file->vnode_ptr->ops->close (file->vnode_ptr);
	}
	free (file);
}

/**
 * Validate the header fields that we currently support. The loader is fairly
 * strict because it keeps the failure modes obvious when a malformed binary is
 * fed to the kernel during development.
 */
bool elf_check_hdr(const elf_header_t* header)
{
	if (!header) {
		return false;
	}

	uint32_t magic =
	    header->e_ident[0] |
	    (header->e_ident[1] << 8) |
	    (header->e_ident[2] << 16) |
	    (header->e_ident[3] << 24);

	if (magic != ELF_MAGIC) {
		LOG_ERROR("ELF magic mismatch: 0x%08x\n", magic);
		return false;
	}

	if (header->e_ident[4] != ELF_CLASS_32 ||
	    header->e_ident[5] != ELF_DATA_LSB ||
	    header->e_ident[6] != ELF_VERSION_CURRENT) {
		LOG_ERROR("Unsupported ELF class/data/version combination\n");
		return false;
	}

	if (header->e_type != ELF_TYPE_EXEC && header->e_type != ELF_TYPE_DYN) {
		LOG_ERROR("Unsupported ELF type %u\n", header->e_type);
		return false;
	}

	if (header->e_machine != ELF_MACHINE_X86 ||
	    header->e_version != ELF_VERSION_CURRENT) {
		LOG_ERROR("Unsupported ELF machine/version (%u/%u)\n",
		          header->e_machine, header->e_version);
		return false;
	}

	if (header->e_phentsize != sizeof(elf_phdr_t) ||
	    header->e_ehsize != sizeof(elf_header_t) ||
	    header->e_phnum == 0) {
		LOG_ERROR("Invalid ELF header sizes or missing program headers\n");
		return false;
	}

	return true;
}


/**
 * Map a single PT_LOAD segment into the supplied address space, copy the file
 * contents and zero any trailing BSS bytes. The routine expects that the
 * caller has validated the header and only passes loadable segments.
 */
int32_t elf_load_seg(file_t* file, pagedir_t* dir, const elf_phdr_t* phdr)
{
	if (!file || !dir || !phdr) {
		return -1;
	}

	if (phdr->p_type != ELF_PT_LOAD) {
		return 0;
	}

	if (phdr->p_memsz == 0) {
		return 0;
	}

	uintptr_t virt_start = phdr->p_vaddr;
	uintptr_t virt_end   = phdr->p_vaddr + phdr->p_memsz;
	uintptr_t map_start  = virt_start & ~0xFFF;
	uintptr_t map_end    = (virt_end + 0xFFF) & ~0xFFF;
	size_t    region_sz  = map_end - map_start;

	uint32_t flags = PTE_PRESENT | PTE_USER;
	if (phdr->p_flags & ELF_PF_W) {
		flags |= PTE_WRITABLE;
	}

	if (!vmm_alloc_region(dir, (void*)map_start, region_sz, flags)) {
		LOG_ERROR("Failed to map segment @0x%08x (size=%zu)\n",
		          (unsigned)map_start, region_sz);
		return -1;
	}

	uint8_t* dest = (uint8_t*)(uintptr_t)virt_start;
	file->f_offset = phdr->p_offset;

	if (phdr->p_filesz > 0) {
		int32_t read = vfs_read(file, dest, phdr->p_filesz);
		if (read != (int32_t)phdr->p_filesz) {
			LOG_ERROR("Segment read failed (%d/%u)\n",
			          read, phdr->p_filesz);
			return -1;
		}
	}

	if (phdr->p_memsz > phdr->p_filesz) {
		memset(dest + phdr->p_filesz, 0, phdr->p_memsz - phdr->p_filesz);
	}

	return 0;
}


/**
 * Top-level loader that opens the file through the VFS, validates it, iterates
 * over all program headers and hands the loadable entries to elf_load_seg. On
 * success the requested entry point is returned via the out parameter.
 */
int32_t elf_load(const char* path, pagedir_t* dir, void** entry)
{
	if (!path || !dir || !entry) {
		return -1;
	}

	file_t* file = vfs_open(path, 0);
	if (!file) {
		LOG_ERROR("elf_load: unable to open %s\n", path);
		return -1;
	}

	elf_header_t header;
	int32_t read = vfs_read(file, &header, sizeof(header));
	if (read != (int32_t)sizeof(header)) {
		LOG_ERROR("elf_load: failed to read header\n");
		elf_close_file(file);
		return -1;
	}

	if (!elf_check_hdr(&header)) {
		elf_close_file(file);
		return -1;
	}

	size_t phdr_bytes = header.e_phentsize * header.e_phnum;
	elf_phdr_t* phdrs = malloc(phdr_bytes);
	if (!phdrs) {
		elf_close_file(file);
		return -1;
	}

	/* Program headers live in one contiguous table, so we just read them all at
	 * once instead of seeking repeatedly. */
	file->f_offset = header.e_phoff;
	read = vfs_read(file, phdrs, phdr_bytes);
	if (read != (int32_t)phdr_bytes) {
		LOG_ERROR("elf_load: failed to read program headers\n");
		free(phdrs);
		elf_close_file(file);
		return -1;
	}

	for (uint16_t i = 0; i < header.e_phnum; ++i) {
		/* Skip non-loadable segments; PT_LOAD entries carry the actual code/data. */
		if (elf_load_seg(file, dir, &phdrs[i]) != 0) {
			free(phdrs);
			elf_close_file(file);
			return -1;
		}
	}

	/* The entry field tells us where to start executing once paging/checks are
	 * set up. */
	*entry = (void*)(uintptr_t)header.e_entry;

	free(phdrs);
	elf_close_file(file);
	return 0;
}
