TARGET = monitor-test
TYPE = ps-exe

SRCS = \
monitor-test.cpp \

ifeq ($(TEST),true)
CPPFLAGS = -Werror
endif
CXXFLAGS = -std=c++20

include ../../../psyqo/psyqo.mk
