# CPPFLAGS and LDFLAGS from the environment are exported to sub-makes along
# with everything appended below, which would build the core with the loader's
# defines. Keep what came from the environment and hand only that to the core.
CORE_CPPFLAGS := $(CPPFLAGS)
CORE_LDFLAGS := $(LDFLAGS)

TARGET = monitor-cart
TYPE = ps-exe
# The resident part has to fit a code cave, so size wins by default.
BUILD ?= LTO

SRCS = \
../../../common/crt0/crt0.s \
main.c \
host-tty.c \
../gpu.c \
../openbios-splash.c \

# The loader shows OpenBIOS's colour bars before installing the monitor.
CPPFLAGS += -DOPENBIOS_SHOW_SPLASH_SCREEN

# The resident half is the retail host's core, copied into the cave by main.c.
CORE = ../retail/core
OBJS += monitor-core-blob.o
EXTRA_DEPS += monitor-core-syms.elf
# The core's BIOS call thunks stay out of the loader's link: it emits its own,
# and the core's copies sit in the cave, out of reach of a j from the loader.
LDFLAGS += -Wl,--just-symbols=monitor-core-syms.elf
CPPFLAGS += -DSIO1_TTY_INSTALL_ONLY
# MONITOR_NO_SLOT=1 leaves the kernel exception handler's patch slot alone:
# the monitor rides the priority-0 chain only (monitor/install.h).
ifneq ($(MONITOR_NO_SLOT),)
CPPFLAGS += -DMONITOR_NO_SLOT
endif

CPPFLAGS += -DMONITOR_LINK_SIO1
MONITOR_SIO1_RELOAD ?= 18
CPPFLAGS += -DMONITOR_SIO1_RELOAD=$(MONITOR_SIO1_RELOAD)
LDFLAGS += -Xlinker --defsym=TLOAD_ADDR=0x801c0000
LDFLAGS += -Xlinker --defsym=__globals=0x100 -Xlinker --defsym=__globals60=0x60

# The cart image: rom.s wraps the PS-EXE built above, linked at 0x1f000000.
all: $(TARGET).rom

$(TARGET).rom: rom.s $(TARGET).ps-exe
	$(CC) $(ARCHFLAGS) -c -o rom.o -Wa,-I. -DPSEXE=\"$(TARGET).ps-exe\" -x assembler-with-cpp rom.s
	$(PREFIX)-ld -EL -Ttext=0x1f000000 -e 0x1f000000 -o $(TARGET).rom.elf rom.o
	$(PREFIX)-objcopy -O binary -j .text $(TARGET).rom.elf $@

# The sub-make writes the .bin along with the .elf. The recipe, though it does
# nothing, is what has make look at the .bin's new time.
$(CORE)/monitor-core.bin: $(CORE)/monitor-core.elf
	@:
monitor-core-syms.elf: $(CORE)/monitor-core.elf
	$(PREFIX)-objcopy --wildcard --strip-symbol="__nugget_bios_*" $(CORE)/monitor-core.elf $@
$(CORE)/monitor-core.elf: export CPPFLAGS := $(CORE_CPPFLAGS)
$(CORE)/monitor-core.elf: export LDFLAGS := $(CORE_LDFLAGS)
$(CORE)/monitor-core.elf: FORCE
	$(MAKE) -C $(CORE) MONITOR_SIO1_RELOAD=$(MONITOR_SIO1_RELOAD)

monitor-core-blob.o: $(CORE)/monitor-core.bin
	cd $(CORE) && $(PREFIX)-objcopy -I binary --set-section-alignment .data=4 --rename-section .data=.rodata,alloc,load,readonly,data,contents -O $(FORMAT) -B mips monitor-core.bin $(CURDIR)/$@

clean::
	rm -f rom.o $(TARGET).rom.elf $(TARGET).rom monitor-core-blob.o monitor-core-syms.elf
	$(MAKE) -C $(CORE) clean

FORCE:
.PHONY: FORCE

include ../../../common.mk
