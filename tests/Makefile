# Every test directory, found by its Makefile.
DIRS := $(patsubst %/Makefile,%,$(wildcard */*/Makefile */*/*/Makefile))

all: $(DIRS:%=all/%)
clean: $(DIRS:%=clean/%)

$(DIRS:%=all/%): all/%:
	$(MAKE) -C $* all

$(DIRS:%=clean/%): clean/%:
	$(MAKE) -C $* clean

# One test at a time, since they all build the same runtime objects. -j still
# applies inside each one.
.NOTPARALLEL:

.PHONY: all clean $(DIRS:%=all/%) $(DIRS:%=clean/%)
