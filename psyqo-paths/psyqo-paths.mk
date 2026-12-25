ifndef PSYQOPATHSDIR
PSYQOPATHSDIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

LIBRARIES += $(PSYQOPATHSDIR)libpsyqo-paths.a

include $(PSYQOPATHSDIR)../psyqo/psyqo.mk

$(PSYQOPATHSDIR)libpsyqo-paths.a: FORCE
	$(MAKE) -C $(PSYQOPATHSDIR) TARGET=psyqo-paths TYPE=library BINDIR= BUILD=$(BUILD) CPPFLAGS_$(BUILD)="$(CPPFLAGS_$(BUILD))" LDFLAGS_$(BUILD)="$(LDFLAGS_$(BUILD))"

clean::
	$(MAKE) -C $(PSYQOPATHSDIR) TARGET=psyqo-paths TYPE=library BINDIR= clean

.PHONY: clean FORCE
endif
