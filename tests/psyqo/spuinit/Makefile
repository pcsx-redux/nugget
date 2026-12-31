TARGET = spuinit
TYPE = ps-exe

SRCS = \
spuinit.cpp \
../../../modplayer/modplayer.c \
../../../players/psmplayer/psmplayer.c \
../../../players/spdplayer/spdplayer.c \
../../../players/xmplayer/xmplayer.c \

ifeq ($(TEST),true)
CPPFLAGS = -Werror
endif
CXXFLAGS = -std=c++20

include ../../../psyqo/psyqo.mk
