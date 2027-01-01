/*

MIT License

Copyright (c) 2019 PCSX-Redux authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/

OUTPUT_ARCH(mips)

EXTERN(_reset)
ENTRY(_reset)

MEMORY {
    kseg0i(rwx): ORIGIN = 0x00000000, LENGTH = 0x500
    kseg0 (rwx): ORIGIN = 0x00000500, LENGTH = 0xdf80 - 0x500
    ram (rwx)  : ORIGIN = 0x80010000, LENGTH = 2M - 0x10000
    rom (rx)   : ORIGIN = 0xbfc00000, LENGTH = 400K
    consts (rx): ORIGIN = 0xbfc66000, LENGTH = 104K
    dcache     : ORIGIN = 0x1f800000, LENGTH = 0x400
}

STACK_SIZE      = 0x10000;

__ram_top       = ORIGIN(ram) + LENGTH(ram);
__sp            = __ram_top - 0x100;

__dcache        = ORIGIN(dcache);
__dcache_top    = ORIGIN(dcache) + LENGTH(dcache);

__data_len_val  = (__data_end - __data_start);
__bss_len_val   = (__bss_end - __bss_start);

__stack_start   = ORIGIN(ram) + LENGTH(ram);

SECTIONS {
    .base (NOLOAD) : {
        __vector_00 = .;
        LONG(0); LONG(0); LONG(0); LONG(0);
        LONG(0); LONG(0); LONG(0); LONG(0);
        LONG(0); LONG(0); LONG(0); LONG(0);
        LONG(0); LONG(0); LONG(0); LONG(0);
        __vector_40 = .;
        LONG(0); LONG(0); LONG(0); LONG(0);
        LONG(0); LONG(0); LONG(0); LONG(0);
        __globals60 = .;
        LONG(0); LONG(0); LONG(0); LONG(0);
        LONG(0); LONG(0); LONG(0); LONG(0);
        __vector_80 = .;
        LONG(0); LONG(0); LONG(0); LONG(0);
        LONG(0); LONG(0); LONG(0); LONG(0);
        __vector_a0 = .;
        LONG(0); LONG(0); LONG(0); LONG(0);
        __vector_b0 = .;
        LONG(0); LONG(0); LONG(0); LONG(0);
        __vector_c0 = .;
        LONG(0); LONG(0); LONG(0); LONG(0);
        __vector_d0 = .;
        LONG(0); LONG(0); LONG(0); LONG(0);
        __vector_e0 = .;
        LONG(0); LONG(0); LONG(0); LONG(0);
        __vector_f0 = .;
        LONG(0); LONG(0); LONG(0); LONG(0);
        __globals = .;
        . = ALIGN(0x200);
        __ramA0table = .;
        . = ALIGN(0x500);
    } > kseg0i

    __text_start = .;
    .text : {
        *(.boot)

        __build_id = .;
        *(.note.gnu.build-id)
        __build_id_end = .;

        . = ALIGN(4);

        *(.init)
        . = ALIGN(4);
        __preinit_array_start = .;
        KEEP (*(SORT(.preinit_array.*)))
        KEEP (*(.preinit_array))
        . = ALIGN(4);
        __preinit_array_end = .;
        __init_array_start = .;
        KEEP (*(SORT(.init_array.*)))
        KEEP (*(.init_array))
        KEEP (*(.ctors))
        . = ALIGN(4);
        __init_array_end = .;

        KEEP (*(SORT_NONE(.fini)))
        . = ALIGN(4);
        __fini_array_start = .;
        KEEP (*(.fini_array))
        KEEP (*(SORT(.fini_array.*)))
        KEEP (*(.dtors))
        . = ALIGN(4);
        __fini_array_end = .;

        *(.text.unlikely .text.*_unlikely .text.unlikely.*)
        *(.text.exit .text.exit.*)
        *(.text.startup .text.startup.*)
        *(.text.hot .text.hot.*)
        *(.text .stub .text.* .gnu.linkonce.t.*)
        . = ALIGN(4);
    } > rom

    . = ALIGN(4);
    __text_end = .;

    .rodata : {
        g_defaultConfiguration = .;
        LONG(4);
        LONG(16);
        LONG(__sp);
        __data_len = .;
        LONG(__data_len_val);
        __bss_len = .;
        LONG(__bss_len_val);
        . = ALIGN(32);
        *(.rodata .rodata.* .rdata .rdata.* .gnu.linkonce.r.* .rodata1)
    } > rom

    . = ALIGN(4);

    .rom_data_start : {
        . = ALIGN(4);
        __rom_data_start = .;
    } > rom

    .data : {
        __data_start = .;
        LONG(0); LONG(0); LONG(0); LONG(0);
        LONG(0); LONG(0); LONG(0); LONG(0);
        LONG(0); LONG(0); LONG(0); LONG(0);
        LONG(0); LONG(0); LONG(0); LONG(0);
        /* Zeros up to 0x1410, but for the exception handler. Some games read
           members of an object through a null pointer and count on what the
           retail kernels have there. They have nothing but zeros at
           0x6ec-0x874 and 0x9ec-0xc90 (only up to 0xc60 on the SCPH-1000):
           Worms Armageddon (Europe) frees the block at *(NULL + 0x834) unless
           it is null. Neorude 2 (Japan) reads through the pointer at 0x140c,
           which is null too. */
        /* The exception handler is where the retail kernels have it, 0xc80
           (it starts with four nops). Its address is in the code at 0x0-0xb,
           which games also read through null pointers: Wai Wai Trump Taisen
           (Japan) takes the word at 4 for the flags of a TIM picture, and
           Fade to Black needs the byte at 5 to be 0x0c. */
        . = 0xc80 - 0x500;
        *vectors.o(.ramtext)
        ASSERT(. <= 0x1410 - 0x500, "The exception handler is too long");
        . = 0x1410 - 0x500;
        *(.ramtext)
        *(.data .data.* .gnu.linkonce.d.*)
        *(.data1)
        *(.sdata .sdata.* .gnu.linkonce.s.*)
        *(.sdata2 .sdata2.* .gnu.linkonce.s2.*)
        *(.got.plt)
        *(.got)
        . = ALIGN(32);
        __data_end = .;
    } > kseg0 AT > rom
    ASSERT(exceptionHandler == 0xc80, "The exception handler has to be at 0xc80")

    .sbss (NOLOAD) : {
        . = ALIGN(32);
        __bss_start = .;
        *(.dynsbss)
        *(.sbss .sbss.* .gnu.linkonce.sb.*)
        *(.scommon)
        *(.dynbss)
        /* The memory card variables come last, so that the low end of the
           exception stack, hardly ever used, covers 0x79f8-0x7c00. Pitfall 3D
           (France) has a stack of its own there, free in the retail kernels,
           for a program that it starts from its first one. */
        *(EXCLUDE_FILE(*backupunit.o) .bss EXCLUDE_FILE(*backupunit.o) .bss.*)
        *(.bss .bss.* .gnu.linkonce.b.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > kseg0

    ASSERT(!DEFINED(__openbios_reserve_code_cave) || (g_exceptionStack & 0x1fffffff) <= 0x79f8,
           "The low end of the exception stack has to cover 0x79f8-0x7c00")

    __heap_start = .;

    __end = .;

    /* The code cave: RAM OpenBIOS never uses, handed out by getCodeCave()
       (OpenBIOS API 1, common/kernel/openbios.h) for resident code loaded
       under it. It is where the retail kernel leaves free RAM between its
       bss and the 0xdf80 patch area, and where the debug monitor's core is
       linked (monitor/hosts/retail/core/core.ld). Kernel data must stay
       below it. Only builds defining __openbios_reserve_code_cave reserve it;
       the others report an empty cave. */
    __openbios_code_cave_end = 0x8000df80;
    __openbios_code_cave_start = DEFINED(__openbios_reserve_code_cave) ? 0x8000c160 : __openbios_code_cave_end;
    ASSERT(!(DEFINED(__openbios_reserve_code_cave) && __bss_end > (__openbios_code_cave_start & 0x1fffffff)),
           "OpenBIOS kernel data (kseg0 .data/.bss) overlaps the code cave at 0x8000c160, see getCodeCave()")

    .consts : {
        *(.font1)
        . = ALIGN(8);
        *(.font2)
        /* 0xbfc7ff32, where the retail ROMs have "System ROM Version". See
           misc.c. */
        . = 0x7ff32 - 0x66000;
        KEEP(*(.versiontext))
        /* 0xbfc7ff52, where the retail ROMs have the letter of their region:
           A, E or J. A by default, see ROM_REGION in README.md. */
        . = 0x7ff52 - 0x66000;
        BYTE(DEFINED(__openbios_rom_region) ? __openbios_rom_region : 0);
        . = ALIGN(0x1000);
    } > consts

    /DISCARD/ : { *(.MIPS.abiflags) }

    /* Everything is statically linked, so discard PLTs. */
    /DISCARD/ : { *(.rel.iplt) *(.rela.iplt) *(.rel.plt) *(.rela.plt) *(.plt) *(.iplt) *(.rel.dyn) }

    /* Discard things that the standard link script drops, too. */
    /DISCARD/ : { *(.note.GNU-stack) *(.gnu_debuglink) *(.gnu.lto_*) }
}
