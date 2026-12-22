TARGET = cdrom-status
TYPE = ps-exe

SRCS = \
cdrom-status.cpp \

ifeq ($(TEST),true)
CPPFLAGS = -Werror
endif
CXXFLAGS = -std=c++20

include ../../../psyqo/psyqo.mk
