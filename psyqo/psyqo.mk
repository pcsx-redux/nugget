ifndef PSYQODIR
PSYQODIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

LIBRARIES += $(PSYQODIR)libpsyqo.a
CPPFLAGS += -I$(PSYQODIR)../third_party/EASTL/include -I$(PSYQODIR)../third_party/EABase/include/Common
CXXFLAGS += -std=c++20

include $(PSYQODIR)../common.mk

# Always asked, but a program is only linked again when the library changed.
$(PSYQODIR)libpsyqo.a: FORCE
	$(MAKE) -C $(PSYQODIR) BUILD=$(BUILD) CPPFLAGS_$(BUILD)="$(CPPFLAGS_$(BUILD))" LDFLAGS_$(BUILD)="$(LDFLAGS_$(BUILD))"

clean::
	$(MAKE) -C $(PSYQODIR) clean

.PHONY: clean FORCE
endif
