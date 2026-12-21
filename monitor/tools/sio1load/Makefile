PREFIX ?= mipsel-none-elf

all: codes.txt

loader.o: loader.s
	$(PREFIX)-as -march=r3000 -o $@ $<

loader.bin: loader.o
	$(PREFIX)-objcopy -O binary -j .text $< $@

codes.txt: loader.bin mkcodes.py
	python3 mkcodes.py $< > $@

clean:
	rm -f loader.o loader.bin codes.txt

.PHONY: all clean
