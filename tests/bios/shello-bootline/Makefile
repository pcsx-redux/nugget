TARGET = shello-bootline
TYPE = ps-exe

SRCS = \
test-bootline.cpp \

CXXFLAGS = -std=c++20
LDFLAGS += -Wl,--defsym=__stack_reserve=0x8000

include ../../../psyqo/snitch.mk
