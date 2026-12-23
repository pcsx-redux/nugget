TARGET = pocketstation-memmap

include ../../common.mk

# Both write to the PocketStation. Without them the test only reads.
ifeq ($(POCKETSTATION_TIMER),true)
CPPFLAGS += -DPOCKETSTATION_TIMER=1
endif

ifeq ($(POCKETSTATION_WRITES),true)
CPPFLAGS += -DPOCKETSTATION_WRITES=1
endif

SRCS += \
pocketstation-memmap.c \

include ../../../common.mk
