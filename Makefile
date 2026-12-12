# BoscoVNA by DA6BOC for the NanoVNA-F HW3.1 (BH5HNU, 4.3", STM32F205). Bare metal, GPL v3 or later.
#   make  ->  build/BoscoVNA-$(VERSION).bin  and  build/update2.bin
# Install: power on holding the middle key, copy update2.bin to the drive that appears, power cycle.
CC      = arm-none-eabi-gcc
OBJCOPY = arm-none-eabi-objcopy
SIZE    = arm-none-eabi-size
CFLAGS  = -mcpu=cortex-m3 -mthumb -O2 -ffunction-sections -fdata-sections -fno-strict-aliasing \
          -Wall -Wextra -std=gnu11 -Isrc
LDFLAGS = -T src/link.ld -nostartfiles -Wl,--gc-sections -specs=nano.specs -specs=nosys.specs
SRCS    = $(wildcard src/*.c)
VERSION = 0.3.7
OUT     = build/BoscoVNA-$(VERSION)

all: $(OUT).bin
# hot paths (drawing, measuring) for speed, the rest for size
FAST    = src/gfx.c src/rf.c src/vna.c src/si5351f.c src/hw.c src/scr_vna.c src/scr_cable.c src/fonts.c src/images.c
SMALL   = $(filter-out $(FAST),$(SRCS))
$(OUT).elf: $(SRCS) $(wildcard src/*.h) src/link.ld
	@mkdir -p build
	$(CC) $(CFLAGS) -c $(FAST) && mv *.o build/ 2>/dev/null; true
	$(CC) $(filter-out -O2,$(CFLAGS)) -Os -c $(SMALL) && mv *.o build/ 2>/dev/null; true
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(addprefix build/,$(notdir $(SRCS:.c=.o))) -lm
$(OUT).bin: $(OUT).elf
	$(OBJCOPY) -O binary $< $@
	cp $@ build/update2.bin
	$(SIZE) $<
fonts:
	python3 tools/mkfont.py
images:
	python3 tools/mkimages.py
clean:
	rm -rf build
.PHONY: all clean fonts images
