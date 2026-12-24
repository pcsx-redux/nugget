TARGET = card-conformance

include ../../common.mk

# 0 for a test card in slot 1, 1 for one in slot 2.
SLOT ?= 0
CPPFLAGS += -DSLOT=$(SLOT)

SRCS += \
card-conformance.c \

include ../../../common.mk
