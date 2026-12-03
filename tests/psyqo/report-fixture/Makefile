TARGET = report-fixture
TYPE = ps-exe

SRCS = \
report-fixture-main.cpp \
report-fixture.cpp \

CXXFLAGS = -std=c++20
LDFLAGS += -Wl,--defsym=__stack_reserve=0x8000

include ../../../psyqo/snitch.mk
