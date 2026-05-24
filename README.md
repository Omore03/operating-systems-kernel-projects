# Operating Systems Kernel Projects

## Overview

This repository collects a progressive sequence of operating systems programming projects implemented in C and assembly. The work covers kernel bootstrapping, low-level initialization, drivers, memory management, process/user support, and filesystem components.

## Why This Project Matters

Operating systems work requires careful reasoning about hardware interfaces, memory layout, concurrency boundaries, and build/test tooling. This repository presents the projects as a systems programming progression while preserving the academic context honestly.

## Key Features

- Boot and protected-mode setup using assembly and linker scripts.
- Kernel initialization, interrupts, descriptor tables, shell/TTY, and syscall-related modules.
- Memory management work including paging/virtual memory and kernel heap components.
- Process/user-program support and ELF-related modules in later stages.
- Filesystem components including FAT12/HFS/VFS modules.
- Python and C test harnesses retained as source-level validation assets.

## Tech Stack

- C
- x86 assembly
- Makefiles and linker scripts
- Python test harnesses
- Low-level kernel and filesystem concepts

## Architecture / Design

The repository is grouped by project milestone:

- PA1 establishes boot, kernel initialization, drivers, libc, and test scaffolding.
- PA2 extends the system with memory management and heap/paging-related modules.
- PA3 extends the kernel with process/user/filesystem-related capabilities.
- PA4 focuses on filesystem modules and related tests in the `s27100077` source tree.

## Repository Structure

```text
pa1/                 Foundational kernel/boot project
pa2/                 Memory-management extension
pa3/                 Process, user-program, and filesystem extension
pa4/                 Filesystem-focused extension
docs/                Progression, setup, and assignment notes
reports/             Original PDFs if retained after approval
```

## Setup Instructions

Toolchain requirements depend on the original course environment and Makefiles. Start by inspecting the Makefile for the PA you want to build.

```bash
cd pa4/s27100077
make
```

If using tests:

```bash
cd pa4/s27100077/tests
pip install -r requirements.txt
pytest
```

Commands may need adjustment depending on compiler, emulator, and host platform availability.

## Usage

Each PA should be treated as a separate milestone. Build and test from the PA-specific source root rather than from the repository root.

## Screenshots / Demo

No emulator screenshots were detected in the local source. Add boot/test screenshots later if available.

## Results / Outputs

The prepared repository copy intentionally excludes compiled outputs such as object files, ELF files, disk images, maps, and Python caches. Rebuild them locally from source when needed.

## Engineering Decisions

- Grouped PA1-PA4 into one repository because later projects build on the earlier kernel structure.
- Preserved source layout where build paths may depend on original directory names.
- Excluded generated artifacts to keep the repository source-focused and reviewable.

## Challenges

- Low-level debugging across boot, memory, process, and filesystem boundaries.
- Maintaining build correctness while progressively extending kernel capabilities.
- Separating meaningful source code from generated artifacts.

## Limitations

- This is academic systems programming work, not a production operating system.
- Build/test commands may depend on the original toolchain and emulator setup.
- Some report/manual PDFs may need public redistribution review.

## Future Improvements

- Add confirmed toolchain setup for Windows/Linux.
- Add emulator screenshots and test transcripts.
- Add per-module diagrams for memory management and filesystem flow.
- Add CI for source-level checks if toolchain support is practical.

## License

MIT License.
