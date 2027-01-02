TARGET = psyqo-lua-tests
TYPE = ps-exe

SRCS = \
test-fixed-point.cpp \
test-panic.cpp \

CXXFLAGS = -std=c++20
LDFLAGS += -Wl,--defsym=__stack_reserve=0x8000

# Named here because snitch.mk pulls in the link rule, which takes the
# libraries it knows by then; psyqo-lua.mk builds them and sets the rest.
LUADIR := $(abspath ../../../psyqo-lua)/
LIBRARIES += $(LUADIR)libpsyqo-lua.a $(LUADIR)../third_party/psxlua/src/liblua.a

include ../../../psyqo/snitch.mk
include ../../../psyqo-lua/psyqo-lua.mk
