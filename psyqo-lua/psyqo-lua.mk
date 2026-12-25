ifndef PSYQOLUADIR
PSYQOLUADIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
ifneq ($(word 2,$(PSYQOLUADIR)),)
$(error nugget cannot build in a path with a space: $(PSYQOLUADIR))
endif

LIBRARIES += $(PSYQOLUADIR)libpsyqo-lua.a $(PSYQOLUADIR)../third_party/psxlua/src/liblua.a

CPPFLAGS += -I$(PSYQOLUADIR)../third_party/psxlua/src
CPPFLAGS += -DLUA_TARGET_PSX

LDFLAGS += \
-Wl,--defsym,luaI_sprintf=sprintf_for_Lua \
-Wl,--defsym,luaI_realloc=libc_realloc \
-Wl,--defsym,luaI_free=libc_free \

include $(PSYQOLUADIR)../psyqo/psyqo.mk

$(PSYQOLUADIR)libpsyqo-lua.a: FORCE
	$(MAKE) -C $(PSYQOLUADIR) TARGET=psyqo-lua TYPE=library BINDIR= BUILD=$(BUILD) CPPFLAGS_$(BUILD)="$(CPPFLAGS_$(BUILD))" LDFLAGS_$(BUILD)="$(LDFLAGS_$(BUILD))"

$(PSYQOLUADIR)../third_party/psxlua/src/liblua.a: FORCE
	$(MAKE) -C $(PSYQOLUADIR)../third_party/psxlua/ psx

clean::
	$(MAKE) -C $(PSYQOLUADIR) TARGET=psyqo-lua TYPE=library BINDIR= clean
	$(MAKE) -C $(PSYQOLUADIR)../third_party/psxlua/ clean

.PHONY: clean FORCE
endif
