# PS-X EXE header info block

PS-X EXE files linked with [ps-exe.ld](../ps-exe.ld), or made by the xmake `ps-exe` rule, carry a
128-byte block in the last bytes of the 2048-byte header. The BIOS reads only the fields up to
0x4B and never loads the header into RAM, so the block costs nothing at run time. Bytes 0x38 to
0x77F stay zero; tools put the region string at 0x4C.

All fields are little-endian.

| Offset | Size | Contents |
|--------|------|----------|
| 0x780 | 4 | `NGTB` |
| 0x784 | 2 | Version, 1 |
| 0x786 | 2 | Block length, 128 |
| 0x788 | 4 | Heap start: `__heap_start` |
| 0x78C | 4 | Heap end: `__stack_start - __stack_reserve`, the limit `common/libc/alloc.c` uses |
| 0x790 | 4 | Stack reserve: `__stack_reserve`, 0 unless set with `-Wl,--defsym=__stack_reserve=<bytes>` |
| 0x794 | 12 | Reserved, zero |
| 0x7A0 | 96 | Program tag: the `.psexe.tag` section, zero-filled |

The heap end already excludes the stack reserve: don't subtract the reserve from it again.

A program fills the tag with a constant in the `.psexe.tag` section:

```c++
struct Tag {
    char name[16];
    uint32_t version;
};
const Tag s_tag __attribute__((section(".psexe.tag"), used)) = {"mygame", 3};
```

The tag goes into the header only, never into the loaded image. The link fails if the section is
larger than 96 bytes. Tools that rewrite the header, such as ps1-packer, do not keep the block.
