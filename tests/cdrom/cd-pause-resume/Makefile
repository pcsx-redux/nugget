TARGET = cd-pause-resume
TYPE = ps-exe
USE_FUNCTION_SECTIONS = false

SRCS = \
../../runtime/alloc.c \
../../runtime/crt0cxx.s \
../../runtime/memory-c.c \
../../runtime/memory-s.s \
../../runtime/runtime.c \
../../runtime/xprintf.c \
../../../common/syscalls/printf.s \
cd-pause-resume.c \

CPPFLAGS = -I. -I../common
CPPFLAGS += -I../../runtime/include

include ../../../common.mk
