ifndef PSYQODIR
PSYQODIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
ifneq ($(word 2,$(PSYQODIR)),)
$(error nugget cannot build in a path with a space: $(PSYQODIR))
endif

LIBRARIES += $(PSYQODIR)libpsyqo.a
CPPFLAGS += -I$(PSYQODIR)../third_party/EASTL/include -I$(PSYQODIR)../third_party/EABase/include/Common
CXXFLAGS += -std=c++20

include $(PSYQODIR)../common.mk

# Always asked, but a program is only linked again when the library changed.
# TARGET, TYPE and BINDIR given to make are the program's, and would win over
# what the library's Makefile says.
$(PSYQODIR)libpsyqo.a: FORCE
	$(MAKE) -C $(PSYQODIR) TARGET=psyqo TYPE=library BINDIR= BUILD=$(BUILD) CPPFLAGS_$(BUILD)="$(CPPFLAGS_$(BUILD))" LDFLAGS_$(BUILD)="$(LDFLAGS_$(BUILD))"

clean::
	$(MAKE) -C $(PSYQODIR) TARGET=psyqo TYPE=library BINDIR= clean

.PHONY: clean FORCE
endif
