TARGET = psyqo-tests
TYPE = ps-exe

SRCS = \
test-fixed-point.cpp \
test-vector.cpp \
test-bitfield.cpp \
test-trigonometry.cpp \
test-soft-math.cpp \
test-msf.cpp \
test-task-queue.cpp \
test-iso9660-parser.cpp \
test-adler32.cpp \
test-bezier.cpp \
test-helix.cpp \
test-primitives.cpp \
test-gte-math.cpp \
test-kernel-callbacks.cpp \
test-bump-allocator.cpp \
test-subdivision.cpp \
test-heap-limit.cpp \
test-memory-card-filesystem.cpp \
test-tim.cpp \
test-gpu.cpp \
test-gpu-live.cpp \
live-gpu.cpp \
test-coroutine.cpp \
test-font.cpp \
test-hwregs.cpp \
test-gte-registers.cpp \
test-kernel-dma.cpp \
test-realloc.cpp \
test-decoder.cpp \
test-cxxglue.cpp \
test-simplepad.cpp \
test-task.cpp \
test-cdrom-loader.cpp \
test-archive-manager.cpp \
../../../psyqo-paths/src/cdrom-loader.cpp \
../../../psyqo-paths/src/archive-manager.cpp \
../../../lz4/lz4.c \
../../../ucl-demo/n2e-d.S \

CXXFLAGS = -std=c++20
LDFLAGS += -Wl,--defsym=__stack_reserve=0x8000

include ../../../psyqo/snitch.mk
