TARGET = shello-cards
TYPE = ps-exe

SRCS = \
../../../shello/carddirectory.cpp \
test-cards.cpp \

CXXFLAGS = -std=c++20
LDFLAGS += -Wl,--defsym=__stack_reserve=0x8000

include ../../../psyqo/snitch.mk
