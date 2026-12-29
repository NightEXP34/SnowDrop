.PHONY: all host mips bundle package clean

CFLAGS_HOST = -Wall -Wextra -Wno-format-truncation -std=c11 -O2 -D_POSIX_C_SOURCE=200809L -D_GNU_SOURCE -pthread
VERSION ?= 0.1.2
CROSS ?= mips-linux-gnu-
CFLAGS_MIPS = -DTARGET_DISC -EL -march=mips32r2 -mabi=32 -mhard-float -mfp64 -mnan=2008 -Os -Wall -Wextra -Wno-format-truncation -std=c11 -D_POSIX_C_SOURCE=200809L -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -ffunction-sections -fdata-sections -pthread
LDFLAGS = -pthread -lm -ldl
LDFLAGS_MIPS = -no-pie -Wl,--dynamic-linker=/lib/ld-linux-mipsn8.so.1,--gc-sections,-z,relro,-z,now -pthread -lm -ldl

SRC = src/main.c src/app_mgr.c src/http_server.c src/ui_disc.c src/wifi_mgr.c src/zip_installer.c src/zip_stream.c src/qr_mini.c src/disc_hw.c src/https_dl.c src/ui_gfx.c src/ui_icons.c src/ui_frost.c src/ui_frost_screens.c src/ui_frost_dialogs.c
INC = -Isrc

all: host

src/web_assets.h: web/index.html tools/embed_web.py
	python3 tools/embed_web.py web/index.html src/web_assets.h

host: src/web_assets.h
	mkdir -p build
	$(CC) $(CFLAGS_HOST) $(INC) $(SRC) -o build/snowdrop $(LDFLAGS)

mips: src/web_assets.h
	mkdir -p build
	$(CROSS)gcc $(CFLAGS_MIPS) $(INC) $(SRC) -o build/snowdrop_mips $(LDFLAGS_MIPS)
	$(CROSS)strip build/snowdrop_mips

bundle: host
	rm -rf dist/snowdrop dist/SnowDrop-v$(VERSION).zip
	mkdir -p dist/snowdrop
	cp disc/app.json dist/snowdrop/app.json
	cp disc/app.conf dist/snowdrop/app.conf
	cp disc/icon.png dist/snowdrop/icon.png
	if [ -f build/snowdrop_mips ]; then cp build/snowdrop_mips dist/snowdrop/snowdrop; else cp build/snowdrop dist/snowdrop/snowdrop; fi
	cd dist && python3 -m zipfile -c SnowDrop-v$(VERSION).zip snowdrop

package: mips
	rm -rf dist/snowdrop dist/SnowDrop-v$(VERSION).zip
	mkdir -p dist/snowdrop
	cp build/snowdrop_mips dist/snowdrop/snowdrop
	cp disc/app.json dist/snowdrop/app.json
	cp disc/app.conf dist/snowdrop/app.conf
	cp disc/icon.png dist/snowdrop/icon.png
	cd dist && python3 -m zipfile -c SnowDrop-v$(VERSION).zip snowdrop

clean:
	rm -rf build dist