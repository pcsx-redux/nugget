TARGET = libc-alloc

include ../../common.mk

# fuzz.c has the allocator in it.
SRCS := $(filter-out %/runtime/alloc.c,$(SRCS))
SRCS += \
alloc.c \
fuzz.c \

include ../../../common.mk
