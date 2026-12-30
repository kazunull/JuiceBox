# JuiceBox fuer PS5 - native App in der normalen Sandbox (x86_64-sie-ps5, ps5-payload-dev/sdk).
# Uebersetzt und bindet die App. Ergebnis: build/ps5/app-pie.elf (noch keine startbare eboot.bin).

VERSION  := 2.01
SDK      ?= C:/ps5-payload-sdk
CC       := clang
LD       := ld.lld

CFILES   := $(filter-out src/gallery.c,$(wildcard src/*.c))
OBJS     := $(patsubst src/%.c,build/ps5/%.o,$(CFILES))

CFLAGS   := -target x86_64-sie-ps5 -std=gnu11 -O2 -Wall -Wno-unused-function \
            -fvisibility-nodllstorageclass=default -fno-stack-protector -fno-plt \
            -ffunction-sections -fdata-sections \
            -isysroot $(SDK) -isystem $(SDK)/target/include -Iinclude \
            '-DKZ_VERSION="$(VERSION)"' -DJB_TRACE_LEVEL=0
LDFLAGS  := -m elf_x86_64 -pie -T native/ps5-pie.ld --eh-frame-hdr -z max-page-size=0x4000 --gc-sections \
            --no-undefined --wrap=malloc --wrap=calloc --wrap=realloc --wrap=free -e _start
# Nur Systembibliotheken, die eine PS5-App wirklich geladen bekommt (Modulliste im Kernel-Log, FW 14.42).
# Jede andere ist zur Laufzeit leer und stuerzt beim ersten Aufruf ab. Einzige Ausnahme SceImeDialog: text_input.c laedt sie.
LIBS     := $(foreach l,kernel SceLibcInternal SceSystemService SceUserService ScePad SceVideoOut SceAudioOut \
            SceNet SceSsl SceHttp SceSysmodule SceImeDialog,$(SDK)/target/lib/lib$(l).so) build/ps5/libSceCommonDialog.so

.PHONY: all clean
all: build/ps5/app-pie.elf build/ps5/probe-pie.elf

# Kleine Test-App fuer den ersten Start auf der Konsole: gleiche Bausteine, keine Oberflaeche.
build/ps5/probe-pie.elf: probe/main.c $(OBJS) build/ps5/app_crt.o build/ps5/libSceCommonDialog.so native/ps5-pie.ld Makefile
	$(CC) $(CFLAGS) -c -o build/ps5/probe.o probe/main.c
	$(LD) $(LDFLAGS) -o $@ build/ps5/app_crt.o build/ps5/probe.o $(filter-out build/ps5/main.o,$(OBJS)) --as-needed $(LIBS)

# Fehlt im SDK: Platzhalter nur zum Binden, die echte Funktion liefert die PS5.
build/ps5/libSceCommonDialog.so: native/common_dialog_stub.c Makefile | build/ps5
	$(CC) $(CFLAGS) -fPIC -c -o build/ps5/common_dialog_stub.o $<
	$(LD) -m elf_x86_64 -shared -soname libSceCommonDialog.sprx -o $@ build/ps5/common_dialog_stub.o

build/ps5/app-pie.elf: $(OBJS) build/ps5/app_crt.o build/ps5/libSceCommonDialog.so native/ps5-pie.ld Makefile
	$(LD) $(LDFLAGS) -o $@ build/ps5/app_crt.o $(OBJS) --as-needed $(LIBS)

build/ps5/app_crt.o: native/app_crt.c Makefile | build/ps5
	$(CC) $(CFLAGS) -c -o $@ $<

build/ps5/%.o: src/%.c $(wildcard include/*.h include/stb/*.h) $(wildcard src/*.inc) Makefile | build/ps5
	$(CC) $(CFLAGS) -c -o $@ $<

build/ps5:
	mkdir -p $@

clean:
	rm -rf build/ps5
