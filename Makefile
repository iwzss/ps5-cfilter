PS5_PAYLOAD_SDK ?= /home/igor/.hermes/cache/scratch/ps5sdk/ps5-payload-sdk
include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
CFLAGS := -Wall -Wextra -O2

all: cfilter.elf

cfilter.elf: cfilter.c colorfilter.h
	$(CC) $(CFLAGS) -o $@ cfilter.c

clean:
	rm -f cfilter.elf

.PHONY: all clean
