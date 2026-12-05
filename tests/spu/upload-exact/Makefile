TARGET = spu-upload-exact
TYPE = ps-exe

SRCS = \
spu-upload-exact.cpp \

ifeq ($(TEST),true)
CPPFLAGS = -Werror
endif
CXXFLAGS = -std=c++20

include ../../../psyqo/psyqo.mk
