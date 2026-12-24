TARGET = shello-cdcheck
TYPE = ps-exe

SRCS = \
../../../shello/cdcheck.cpp \
shello-cdcheck.cpp \

ifeq ($(TEST),true)
CPPFLAGS = -Werror
endif
CXXFLAGS = -std=c++20

include ../../../psyqo/psyqo.mk
