# Setup Notes

The original projects use Makefiles and low-level toolchain assumptions. Before publishing build claims, validate the exact compiler, assembler, linker, emulator, and Python test requirements.

General workflow:

```bash
cd pa4/s27100077
make
```

Test workflow, where available:

```bash
cd tests
pip install -r requirements.txt
pytest
```

Generated files such as `.o`, `.elf`, `.img`, `.map`, and cache folders are intentionally excluded from the prepared repository copy.
