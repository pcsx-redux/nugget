ifndef SNITCHDIR
SNITCHDIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))snitch/
ifneq ($(word 2,$(SNITCHDIR)),)
$(error nugget cannot build in a path with a space: $(SNITCHDIR))
endif

# snitch-main.cpp reads its arguments from the PCDRV host, through args.c.
SRCS += $(SNITCHDIR)../../common/crt0/args.c
LIBRARIES += $(SNITCHDIR)libsnitch.a
# The main in libsnitch.a. What calls it is in libpsyqo.a, later on the line.
LDFLAGS += -Wl,-u,main
OBJS += $(TARGET)-suite-name.o
CPPFLAGS += -I$(SNITCHDIR)../../third_party/snitch

include $(SNITCHDIR)../../psyqo/psyqo.mk

$(SNITCHDIR)libsnitch.a: FORCE
	$(MAKE) -C $(SNITCHDIR) TARGET=snitch TYPE=library BINDIR= BUILD=$(BUILD)

# The suite's name in the report, from TARGET.
$(TARGET)-suite-name.o: $(SNITCHDIR)suite-name.c
ifneq ($(dir $(TARGET)),./)
	$(MKDIR_P) $(dir $@)
endif
	$(CC) $(ARCHFLAGS) -DSNITCH_SUITE=$(TARGET) -c -o $@ $<

clean::
	$(MAKE) -C $(SNITCHDIR) TARGET=snitch TYPE=library BINDIR= clean

.PHONY: clean FORCE
endif
