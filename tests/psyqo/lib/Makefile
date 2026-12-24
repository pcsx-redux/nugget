TARGET = psyqo-tests
TYPE = ps-exe

SRCS = \
test-fixed-point.cpp \
test-vector.cpp \
test-trigonometry.cpp \
test-soft-math.cpp \
test-msf.cpp \
test-adler32.cpp \
test-bezier.cpp \
test-helix.cpp \
test-primitives.cpp \
test-gte-math.cpp \
test-kernel-callbacks.cpp \
test-bump-allocator.cpp \
test-heap-limit.cpp \
test-memory-card-filesystem.cpp \
test-tim.cpp \
test-gpu.cpp \
test-font.cpp \
test-hwregs.cpp \
test-gte-registers.cpp \
test-kernel-dma.cpp \
test-realloc.cpp \
test-decoder.cpp \
test-cxxglue.cpp \
test-task.cpp \
test-cdrom-loader.cpp \
../../../psyqo-paths/src/cdrom-loader.cpp \

CXXFLAGS = -std=c++20
LDFLAGS += -Wl,--defsym=__stack_reserve=0x8000

include ../../../psyqo/snitch.mk
