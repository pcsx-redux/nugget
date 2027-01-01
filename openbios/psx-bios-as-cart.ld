/*

MIT License

Copyright (c) 2021 PCSX-Redux authors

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

EXTERN(_cartBoot)
/* A MONITOR build overrides the entry with --defsym=ENTRYPOINT=... */
_entry = DEFINED(ENTRYPOINT) ? ENTRYPOINT : _cartBoot;
ENTRY(_entry)

/* Base and size of the region the image is linked to run from. Defaults to the
   legacy cheat-cart target (EXP1 KSEG1, 0xbf000000, 512K) so the stock cart
   build is unchanged. The H2x00 resident monitor overrides these via
   --defsym to relink into the devkit SRAM (EXP3, 0xbfa00000, 2M). Mirrors the
   DEFINED()-guarded TLOAD_ADDR pattern in ps-exe.ld. */
ROM_BASE = DEFINED(ROM_BASE) ? ROM_BASE : 0xbf000000;
ROM_SIZE = DEFINED(ROM_SIZE) ? ROM_SIZE : 512K;

MEMORY {
    kseg0i(rwx): ORIGIN = 0x00000000, LENGTH = 0x500
    kseg0 (rwx): ORIGIN = 0x00000500, LENGTH = 0xdf80 - 0x500
    ram (rwx)  : ORIGIN = 0x80010000, LENGTH = 2M - 0x10000
    rom (rx)   : ORIGIN = ROM_BASE, LENGTH = ROM_SIZE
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
        LONG(0);
        . = ALIGN(0x80);
        LONG(_cartBoot);
        BYTE(0x4C); BYTE(0x69); BYTE(0x63); BYTE(0x65);
        BYTE(0x6E); BYTE(0x73); BYTE(0x65); BYTE(0x64);
        BYTE(0x20); BYTE(0x62); BYTE(0x79); BYTE(0x20);
        BYTE(0x53); BYTE(0x6F); BYTE(0x6E); BYTE(0x79);
        BYTE(0x20); BYTE(0x43); BYTE(0x6F); BYTE(0x6D);
        BYTE(0x70); BYTE(0x75); BYTE(0x74); BYTE(0x65);
        BYTE(0x72); BYTE(0x20); BYTE(0x45); BYTE(0x6E);
        BYTE(0x74); BYTE(0x65); BYTE(0x72); BYTE(0x74);
        BYTE(0x61); BYTE(0x69); BYTE(0x6E); BYTE(0x6D);
        BYTE(0x65); BYTE(0x6E); BYTE(0x74); BYTE(0x20);
        BYTE(0x49); BYTE(0x6E); BYTE(0x63); BYTE(0x2E);
        BYTE(0x00);

        . = ALIGN(4);

        KEEP(*(.boot))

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
        /* Low RAM stays zero up to 0x1410, but for the exception handler at
           0xc80, see psx-bios.ld. */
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
    ASSERT(__data_start == 0x500, "PACK_DATA in the Makefile unpacks .data to 0x500")
    ASSERT(exceptionHandler == 0xc80, "The exception handler has to be at 0xc80")

    .sbss (NOLOAD) : {
        . = ALIGN(32);
        __bss_start = .;
        *(.dynsbss)
        *(.sbss .sbss.* .gnu.linkonce.sb.*)
        *(.scommon)
        *(.dynbss)
        *(.bss .bss.* .gnu.linkonce.b.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > kseg0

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

    /DISCARD/ : { *(.MIPS.abiflags) }

    /* Everything is statically linked, so discard PLTs. */
    /DISCARD/ : { *(.rel.iplt) *(.rela.iplt) *(.rel.plt) *(.rela.plt) *(.plt) *(.iplt) *(.rel.dyn) }

    /* Discard things that the standard link script drops, too. */
    /DISCARD/ : { *(.note.GNU-stack) *(.gnu_debuglink) *(.gnu.lto_*) }
}
