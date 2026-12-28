TARGET = pad-analog
TYPE = ps-exe

SRCS = \
pad-analog.cpp \

ifeq ($(PCSX_TESTS),true)
CPPFLAGS = -DPCSX_TESTS=1
endif
CXXFLAGS = -std=c++20

include ../../../psyqo/psyqo.mk
