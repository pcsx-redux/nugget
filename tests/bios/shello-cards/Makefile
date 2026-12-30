TARGET = shello-cards
TYPE = ps-exe

SRCS = \
../../../shello/carddirectory.cpp \
test-cards.cpp \
test-ports.cpp \

# Stand-ins for some of the headers that test-ports.cpp includes, found before the real ones.
CPPFLAGS += -Istand-in
CXXFLAGS = -std=c++20
LDFLAGS += -Wl,--defsym=__stack_reserve=0x8000

include ../../../psyqo/snitch.mk
