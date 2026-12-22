TARGET = pocketstation-memmap

include ../../common.mk

ifeq ($(POCKETSTATION_WRITES),true)
CPPFLAGS += -DPOCKETSTATION_WRITES=1
endif

SRCS += \
pocketstation-memmap.c \

include ../../../common.mk
