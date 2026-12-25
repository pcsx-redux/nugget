BUILD ?= Release

PREFIX ?= mipsel-none-elf
FORMAT ?= elf32-littlemips

ROOTDIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

CC  = $(PREFIX)-gcc
CXX = $(PREFIX)-g++
AR  = $(PREFIX)-gcc-ar

TYPE ?= cpe
LDSCRIPT ?= $(ROOTDIR)$(TYPE).ld
ifeq ($(strip $(OVERLAYSCRIPT)),)
OVERLAYSCRIPT := $(ROOTDIR)nooverlay.ld
endif

LDSCRIPTS = $(OVERLAYSCRIPT) $(LDSCRIPT) $(EXTRA_LDSCRIPT)

USE_FUNCTION_SECTIONS ?= true

ARCHFLAGS = -march=mips1 -mabi=32 -EL -fno-pic -mno-shared -mno-abicalls -mfp32 -mno-llsc
ARCHFLAGS += -fno-stack-protector -nostdlib -ffreestanding
ifeq ($(USE_FUNCTION_SECTIONS),true)
CPPFLAGS += -ffunction-sections
endif
CPPFLAGS += -fdata-sections -mno-gpopt -fomit-frame-pointer
CPPFLAGS += -fno-builtin -fno-strict-aliasing -Wno-attributes

# gcc 16 folds volatile loads into the following operation and can narrow a
# 32-bit hardware register read to lhu/lbu. Probed so older compilers still build.
# Asked of the compiler with no redirection so the probe also works under cmd.exe.
NOFUSEVOLATILE := $(if $(filter -ffuse-ops-with-volatile-access,$(shell $(CC) -Q --help=target --help=optimizers)),-fno-fuse-ops-with-volatile-access)
CPPFLAGS += $(NOFUSEVOLATILE)
LDFLAGS += $(NOFUSEVOLATILE)
CPPFLAGS += $(ARCHFLAGS)
CPPFLAGS += -I$(ROOTDIR)
CPPFLAGS += $(foreach f, $(DEFINES), -D$(f))

LDFLAGS += -Wl,-Map=$(BINDIR)$(TARGET).map -nostdlib $(foreach script, $(LDSCRIPTS), -T$(script)) -static -Wl,--gc-sections
LDFLAGS += $(ARCHFLAGS) -Wl,--oformat=$(FORMAT)

CPPFLAGS_Release += -Os
LDFLAGS_Release += -Os

CPPFLAGS_ReleaseFast += -O3
LDFLAGS_ReleaseFast += -O3

CPPFLAGS_LTO += -Os -flto -ffat-lto-objects
LDFLAGS_LTO += -Os -flto -ffat-lto-objects

CPPFLAGS_LTOFast += -O3 -flto -ffat-lto-objects
LDFLAGS_LTOFast += -O3 -flto -ffat-lto-objects

CPPFLAGS_Debug += -O0
CPPFLAGS_SmallDebug += -Og
# Optimized, with every function entry and exit calling the psyqo shadow
# call stack hooks (psyqo/shadow-stack.hh). Only links against psyqo.
# Inlined functions get the hooks too, so two headers are left out: the
# syscall wrappers, some of which never return and would leave their entry
# on the shadow stack, and the fixed-point operators, which made four of
# the five hook pairs per call of the scratchpad-stack example's recursion.
CPPFLAGS_FastDebug += -O2 -finstrument-functions
CPPFLAGS_FastDebug += -finstrument-functions-exclude-file-list=common/syscalls/,psyqo/fixed-point.hh
CPPFLAGS_FastDebug += -DPSYQO_SHADOW_STACK
LDFLAGS_FastDebug += -O2
CPPFLAGS_Coverage += -Og

LDFLAGS += -g
CPPFLAGS += -g

CPPFLAGS += $(CPPFLAGS_$(BUILD))
LDFLAGS += $(LDFLAGS_$(BUILD))

CXXFLAGS += -fno-exceptions -fno-rtti

OBJS += $(addsuffix .o, $(basename $(SRCS)))

# Two different sources with the same basename would build the same object.
# The same source listed twice is fine: openbios adds its whole source list
# again for clean.
SRCS_STEMS := $(basename $(sort $(abspath $(SRCS))))
SRCS_DUPES := $(foreach s,$(sort $(SRCS_STEMS)),$(if $(word 2,$(filter $(s),$(SRCS_STEMS))),$(s)))
ifneq ($(strip $(SRCS_DUPES)),)
$(error These sources would all build the same object: $(foreach f,$(SRCS),$(if $(filter $(abspath $(basename $(f))),$(SRCS_DUPES)),$(f))))
endif

# In `make clean all`, make can look at the files before they are deleted, and
# find nothing to do. So the cleaning comes first, whatever -j says, and
# another make builds all, with the same variables and jobs. Any other goal
# next to clean is built here, one recipe at a time.
CLEAN_AND_MORE := $(if $(filter clean deepclean,$(MAKECMDGOALS)),$(filter-out clean deepclean,$(MAKECMDGOALS)))
ifneq ($(CLEAN_AND_MORE),)
.NOTPARALLEL:
endif

ifneq ($(filter all,$(CLEAN_AND_MORE)),)
all: all-after-clean
all-after-clean: $(filter clean deepclean,$(MAKECMDGOALS))
	$(MAKE) -f $(firstword $(MAKEFILE_LIST)) all
.PHONY: all-after-clean
else ifeq ($(TYPE), library)
all: dep $(BINDIR)lib$(TARGET).a
else
all: dep $(LIBRARIES) $(BINDIR)$(TARGET).$(TYPE) $(foreach ovl, $(OVERLAYSECTION), $(BINDIR)Overlay$(ovl))
endif

$(BINDIR)Overlay%: $(BINDIR)$(TARGET).elf
	$(PREFIX)-objcopy -j $(@:$(BINDIR)Overlay%=%) -O binary $< $(BINDIR)Overlay$(@:$(BINDIR)Overlay%=%)

$(BINDIR)$(TARGET).$(TYPE): $(BINDIR)$(TARGET).elf
	$(PREFIX)-objcopy $(addprefix -R , $(OVERLAYSECTION)) -O binary $< $@

# The program is linked again when a linker script changes, or when what it is
# linked with does: another TYPE, other LDFLAGS, another list of objects or
# libraries. The stamp works like the ones of the flags further down. There is
# one per output file, next to the sources, where the ones of several programs
# do not meet, and BINDIR does not have to exist yet. A linker script the linker
# finds through -L is not tracked.
LINK_STAMP :=
ifneq ($(TYPE), library)
ifeq ($(filter 3.% 4.0 4.0.% 4.1 4.1.%,$(MAKE_VERSION)),)
LINK_STAMP := $(subst :,_,$(subst /,_,$(BINDIR)$(TARGET))).link.dep
LINK_NOW := CC=$(CC);TYPE=$(TYPE);LDSCRIPTS=$(LDSCRIPTS);LDFLAGS=$(LDFLAGS);OBJS=$(OBJS);LIBRARIES=$(LIBRARIES)
ifneq ($(LINK_NOW),$(file <$(LINK_STAMP)))
$(file >$(LINK_STAMP),$(LINK_NOW))
endif
endif
endif

$(BINDIR)$(TARGET).elf: $(OBJS) $(LIBRARIES) $(EXTRA_DEPS) $(wildcard $(LDSCRIPTS)) $(LINK_STAMP)
ifneq ($(strip $(BINDIR)),)
	mkdir -p $(BINDIR)
endif
# TARGET can hold a directory, as in build/foo, which a fresh clone does not have.
ifneq ($(dir $(TARGET)),./)
	mkdir -p $(dir $@)
endif
	$(CC) -g -o $(BINDIR)$(TARGET).elf $(OBJS) $(LDFLAGS) $(LIBRARIES)

$(BINDIR)lib$(TARGET).a: $(OBJS) $(EXTRA_DEPS)
ifneq ($(strip $(BINDIR)),)
	mkdir -p $(BINDIR)
endif
	$(AR) rcs $(BINDIR)lib$(TARGET).a $(OBJS)

%.o: %.s
	$(CC) $(ARCHFLAGS) $(ASFLAGS) -I$(ROOTDIR) -g -c -Wa,--MD,$(basename $@).dep -o $@ $<

# The source named in SRCS is the one an object is built from, even when
# another file with the same basename sits next to it. The recipes are
# make's built-in ones.
SRCS_C   := $(sort $(filter %.c,$(SRCS)))
SRCS_CPP := $(sort $(filter %.cpp,$(SRCS)))
SRCS_CC  := $(sort $(filter %.cc,$(SRCS)))
SRCS_S   := $(sort $(filter %.s,$(SRCS)))
SRCS_SPP := $(sort $(filter %.S,$(SRCS)))

ifneq ($(SRCS_C),)
$(SRCS_C:.c=.o): %.o: %.c
	$(COMPILE.c) $(OUTPUT_OPTION) $<
$(SRCS_C:.c=.dep): %.dep: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -M -MP -MT $(addsuffix .o, $(basename $@)) -MT $@ -MF $@ $<
endif
ifneq ($(SRCS_CPP),)
$(SRCS_CPP:.cpp=.o): %.o: %.cpp
	$(COMPILE.cpp) $(OUTPUT_OPTION) $<
$(SRCS_CPP:.cpp=.dep): %.dep: %.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -M -MP -MT $(addsuffix .o, $(basename $@)) -MT $@ -MF $@ $<
endif
ifneq ($(SRCS_CC),)
$(SRCS_CC:.cc=.o): %.o: %.cc
	$(COMPILE.cc) $(OUTPUT_OPTION) $<
$(SRCS_CC:.cc=.dep): %.dep: %.cc
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -M -MP -MT $(addsuffix .o, $(basename $@)) -MT $@ -MF $@ $<
endif
ifneq ($(SRCS_S),)
$(SRCS_S:.s=.o): %.o: %.s
	$(CC) $(ARCHFLAGS) $(ASFLAGS) -I$(ROOTDIR) -g -c -Wa,--MD,$(basename $@).dep -o $@ $<
$(SRCS_S:.s=.dep): %.dep: %.s
	touch $@
endif
ifneq ($(SRCS_SPP),)
$(SRCS_SPP:.S=.o): %.o: %.S
	$(COMPILE.S) $(OUTPUT_OPTION) $<
endif

%.dep: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -M -MP -MT $(addsuffix .o, $(basename $@)) -MT $@ -MF $@ $<

%.dep: %.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -M -MP -MT $(addsuffix .o, $(basename $@)) -MT $@ -MF $@ $<

%.dep: %.cc
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -M -MP -MT $(addsuffix .o, $(basename $@)) -MT $@ -MF $@ $<

# Assembling the object fills this in with the files its source includes.
%.dep: %.s
	touch $@

# An include that is gone, but still in an old .dep, only means a rebuild.
%.inc: ;

DEPS := $(patsubst %.cpp, %.dep,$(filter %.cpp,$(SRCS)))
DEPS += $(patsubst %.cc,  %.dep,$(filter %.cc,$(SRCS)))
DEPS +=	$(patsubst %.c,   %.dep,$(filter %.c,$(SRCS)))
DEPS += $(patsubst %.s,   %.dep,$(filter %.s,$(SRCS)))

# Each object depends on a file next to it holding the flags it was compiled
# with, so a build with other DEFINES, BUILD or CPPFLAGS rebuilds it instead of
# mixing objects from both. The file is per source, not per target, because two
# targets can compile the same source with different flags. It is rewritten
# only when the flags change, and is named .dep so the usual ignore patterns
# cover it. Flags added after this file is included are not tracked. Reading a
# file needs GNU make 4.2.
FLAGS_STAMPS := $(addsuffix .flags.dep, $(basename $(SRCS)))
ifeq ($(filter 3.% 4.0 4.0.% 4.1 4.1.%,$(MAKE_VERSION)),)
FLAGS_NOW := CC=$(CC);CXX=$(CXX);ARCHFLAGS=$(ARCHFLAGS);TARGET_ARCH=$(TARGET_ARCH);CPPFLAGS=$(CPPFLAGS);CFLAGS=$(CFLAGS);CXXFLAGS=$(CXXFLAGS);ASFLAGS=$(ASFLAGS)
define FLAGS_TRACK
ifneq ($$(FLAGS_NOW),$$(file <$(1).flags.dep))
$$(file >$(1).flags.dep,$$(FLAGS_NOW))
endif
$(1).o $(1).dep: $(1).flags.dep
endef
$(foreach b,$(basename $(SRCS)),$(eval $(call FLAGS_TRACK,$(b))))
endif

dep: $(DEPS)

# With another goal next to it, clean keeps the stamps, which are written while
# this file is read, before anything runs.
ifneq ($(CLEAN_AND_MORE),)
$(OBJS): | clean
endif

clean::
	rm -f $(OBJS) $(BINDIR)*.a $(BINDIR)Overlay.* $(BINDIR)*.elf $(BINDIR)*.ps-exe $(BINDIR)*.map $(BINDIR)$(TARGET).cpe $(BINDIR)$(TARGET).$(TYPE) $(DEPS) $(if $(CLEAN_AND_MORE),,$(FLAGS_STAMPS) $(LINK_STAMP))

ifneq ($(MAKECMDGOALS), clean)
ifneq ($(MAKECMDGOALS), deepclean)
-include $(DEPS)
endif
endif

.PHONY: clean dep all
