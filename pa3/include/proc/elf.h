#ifndef _ELF_H
#define _ELF_H
//*****************************************************************************
//*
//*  @file		elf.h
//*  @author    Abdul Rafay (abdul.rafay@lums.edu.pk)
//*  @brief		Interface for dealing with elf files. Contains support for 
//*             32 bit elf files only for now.
//*  @version	
//*
//****************************************************************************/
//-----------------------------------------------------------------------------
// 		REQUIRED HEADERS
//-----------------------------------------------------------------------------

#include <fs/vfs.h>
#include <mm/vmm.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

//-----------------------------------------------------------------------------
// 		INTERFACE DEFINES/TYPES
//-----------------------------------------------------------------------------

//! Defines for the ELF header
//! defines the magic number for ELF files
#define ELF_MAGIC 				0x464C457F

//! elf class
// 32-bit or 64-bit
#define ELF_CLASS_NONE 			0
#define ELF_CLASS_32 			1
#define ELF_CLASS_64 			2

//! endianness
#define ELF_DATA_NONE 			0
#define ELF_DATA_LSB 			1
#define ELF_DATA_MSB 			2

//! current version of the ELF format
#define ELF_VERSION_CURRENT 	1

//! ABI (sticking with only system V ABI for simplicity)
#define ELF_OSABI_SYSV 		   	0
#define ELF_ABIVERSION_CURRENT 	0

//! ELF file types
#define ELF_TYPE_NONE 		   	0
#define ELF_TYPE_REL 		   	1  // Relocatable file
#define ELF_TYPE_EXEC 		   	2  // Executable file
#define ELF_TYPE_DYN 		   	3  // Shared object file
#define ELF_TYPE_CORE 		   	4  // Core file

//! ISA defines
#define ELF_MACHINE_NONE 	   	0x0
#define ELF_MACHINE_X86 	   	0x3
#define ELF_MACHINE_ARM 	   	0x28
#define ELF_MACHINE_AARCH64    	0xB7
#define ELF_MACHINE_X86_64     	0x3E

//! ELF flags
#define ELF_FLAG_NONE 		   	0x0

#define ELF_PT_NULL 	   		0x0
#define ELF_PT_LOAD 	   		0x1
#define ELF_PT_DYNAMIC 	   		0x2
#define ELF_PT_INTERP 	   		0x3
#define ELF_PT_NOTE 	   		0x4
#define ELF_PT_SHLIB 	   		0x5
#define ELF_PT_PHDR 	   		0x6

//! Segment flags
#define ELF_PF_R 	   			0x4
#define ELF_PF_W 	   			0x2
#define ELF_PF_X 	   			0x1

//! section header types (only relevant ones included)
#define ELF_SHT_NULL 	   		0x0
#define ELF_SHT_PROGBITS   		0x1
#define ELF_SHT_SYMTAB 	   		0x2
#define ELF_SHT_STRTAB 	   		0x3

#define ELF_SHF_WRITE 	   		0x1
#define ELF_SHF_ALLOC 	   		0x2
#define ELF_SHF_EXECINSTR  		0x4

//-----------------------------------------------------------------------------
// 		INTERFACE DATA STRUCTURES
//-----------------------------------------------------------------------------

//! Represents the header at the start of every 32-bit ELF binary.
typedef struct elf_header {
	uint8_t     e_ident[16];   //!< ELF identification bytes
	uint16_t    e_type;        //!< Object file type (exec, dyn, etc.)
	uint16_t    e_machine;     //!< Target ISA
	uint32_t    e_version;     //!< ELF version
	uint32_t    e_entry;       //!< Entry point virtual address
	uint32_t    e_phoff;       //!< Program header table file offset
	uint32_t    e_shoff;       //!< Section header table file offset
	uint32_t    e_flags;       //!< Processor-specific flags
	uint16_t    e_ehsize;      //!< ELF header size
	uint16_t    e_phentsize;   //!< Size of a single program header
	uint16_t    e_phnum;       //!< Number of program headers
	uint16_t    e_shentsize;   //!< Size of a section header entry
	uint16_t    e_shnum;       //!< Number of section header entries
	uint16_t    e_shstrndx;    //!< Section header string table index

} __attribute__((packed)) elf_header_t;

//! Represents a single ELF program header table entry.
typedef struct elf_program_header {
	uint32_t    p_type;     //!< Segment type (PT_LOAD, etc.)
	uint32_t    p_offset;   //!< Offset of segment within file
	uint32_t    p_vaddr;    //!< Virtual address to map at
	uint32_t    p_paddr;    //!< Physical address (unused)
	uint32_t    p_filesz;   //!< Size in file
	uint32_t    p_memsz;    //!< Size in memory (can be > file)
	uint32_t    p_flags;    //!< Segment flags (R/W/X)
	uint32_t    p_align;    //!< Alignment requirement

} __attribute__((packed)) elf_phdr_t;

//-----------------------------------------------------------------------------
// 		INTERFACE FUNCTION PROTOTYPES
//-----------------------------------------------------------------------------

//! Validates the ELF header and returns true when supported.
bool        elf_check_hdr      (const elf_header_t* header);

//! Loads a single PT_LOAD segment described by the provided header.
int32_t     elf_load_seg       (file_t* file, pagedir_t* dir,
                                const elf_phdr_t* phdr);

//! Loads an ELF binary located at path into the supplied address space.
int32_t     elf_load           (const char* path, pagedir_t* dir,
                                void** entry);

//*****************************************************************************
//**
//** 	END elf.h
//**
//*****************************************************************************
#endif // _ELF_H
