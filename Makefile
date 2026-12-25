# BRIGHT.EXE: LCD backlight brightness with Fn+F7 / Fn+F8, display stretch with Fn+F9 (Toshiba Tecra 8200, Windows 98).
# MinGW-w64 i686 cross compiler, no C runtime.
#
#   make          builds build/bright.exe and checks it (tools/pecheck.py)
#   make clean

CROSS   ?= i686-w64-mingw32-
CC      := $(CROSS)gcc
OBJDUMP := $(CROSS)objdump
PYTHON  ?= python3 -I

CFLAGS  := -std=gnu99 -Os -Wall -Wextra -march=pentium2 -mtune=pentium3 \
           -ffreestanding -fno-tree-loop-distribute-patterns -fno-stack-protector \
           -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident -fno-common
LDFLAGS := -nostdlib -s \
           -Wl,--entry,_WinMainCRTStartup \
           -Wl,--subsystem,windows:4.0 \
           -Wl,--major-os-version,4,--minor-os-version,0 \
           -Wl,--major-image-version,0,--minor-image-version,0 \
           -Wl,--file-alignment,0x200,--section-alignment,0x1000 \
           -Wl,--disable-dynamicbase,--disable-nxcompat
LIBS    := -luser32 -lkernel32 -lgcc
EXE     := build/bright.exe

all: $(EXE) check

build/%.o: %.c stretch.h | build
	$(CC) $(CFLAGS) -c -o $@ $<

$(EXE): build/bright.o build/stretch.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)
	$(PYTHON) tools/pecheck.py fixup $@

check: $(EXE)
	$(PYTHON) tools/pecheck.py check $(EXE)
	@if $(OBJDUMP) -d $(EXE) | grep -q -E '%xmm|%ymm'; then \
	    echo "ERROR: the code uses SSE/AVX registers"; exit 1; fi

build:
	mkdir -p build

clean:
	rm -rf build

.PHONY: all check clean
