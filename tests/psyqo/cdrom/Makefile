TARGET = cdrom
TYPE = ps-exe

SRCS = \
cdrom.cpp \

ifeq ($(TEST),true)
CPPFLAGS = -Werror
endif
CXXFLAGS = -std=c++20 -fcoroutines

include ../../../psyqo/psyqo.mk
