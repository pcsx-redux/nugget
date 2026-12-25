# check.sh only builds the objects.
TARGET = cop2delayslot
TYPE = library

SRCS = kernels.cpp inline-n.c

# Comes last on the command line, after common.mk's -g. The line labels of the
# debug information keep the assembler from filling most delay slots.
# Two macros with the same opcode keep a function each.
TARGET_ARCH = -g0 -fno-ipa-icf

include ../../../psyqo/psyqo.mk
