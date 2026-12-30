# JuiceBox - OpenOrbis PS4 Toolchain
# Build:  make            (eboot.bin + .pkg)
#         make eboot.bin  (nur ELF/eboot)
# Benoetigt: OO_PS4_TOOLCHAIN, clang, ld.lld (Windows: MSYS2-make + LLVM)

TITLE       := JuiceBox
# Format N.NN: param.sfo APP_VER/VERSION verlangen NN.NN.
VERSION     := 2.00
TITLE_ID    := KZMU00001
CONTENT_ID  := IV0000-KZMU00001_00-KAZUMUSIC0000000

# Grafik: sceVideoOut + Software-Renderer (kein Piglet/GLES2, keine Shader).
LIBS        := -lc -lkernel -lm \
               -lSceSysmodule -lSceSystemService -lSceUserService -lScePad \
               -lSceVideoOut -lSceAudioOut -lSceNet -lSceSsl -lSceHttp -lSceImeDialog \
               -lSceMusicCoreServerClientJsEx

EMPTY       :=
BACKSLASH   := \$(EMPTY)
TOOLCHAIN   := $(subst $(BACKSLASH),/,$(OO_PS4_TOOLCHAIN))
ifeq ($(TOOLCHAIN),)
    $(error OO_PS4_TOOLCHAIN ist nicht gesetzt)
endif
GOLDHEN_SDK := $(firstword $(wildcard third_party/GoldHEN_Plugins_SDK ../third_party/GoldHEN_Plugins_SDK))
BGM_PRX     := kazumusic_bgm.prx
SRCDIR      := src
INCDIR      := include
INTDIR      := build
# assets/emblems sind 512-px-Vorlagen (tools/emblems.py) und gehoeren nicht ins Paket
ASSETS      := $(filter-out assets/emblems assets/emblems/% assets/emojis assets/emojis/%,$(wildcard assets/**/*))
LIBMODULES  := $(wildcard sce_module/*)

CFILES      := $(filter-out $(SRCDIR)/gallery.c,$(wildcard $(SRCDIR)/*.c))
OBJS        := $(patsubst $(SRCDIR)/%.c,$(INTDIR)/%.o,$(CFILES))

# Hintergrund-Modul (laeuft in SceShellUI): eigene Objekte, gegen SceLibcInternal gelinkt
BGM_SRCS    := $(SRCDIR)/bgm/bgm_main.c $(SRCDIR)/engine.c $(SRCDIR)/player.c \
               $(SRCDIR)/net.c $(SRCDIR)/log.c $(SRCDIR)/music_api.c $(SRCDIR)/json_scan.c
BGM_OBJS    := $(patsubst $(SRCDIR)/%.c,$(INTDIR)/bgm_obj/%.o,$(BGM_SRCS))
BGM_CRT     := $(INTDIR)/bgm_obj/crtprx.o
BGM_LIBS    := -lSceLibcInternal -lkernel -lSceSysmodule -lSceAudioOut -lSceUserService \
               -lSceNet -lSceSsl -lSceHttp

CFLAGS      := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -c -std=gnu11 -O2 \
               -Wall -Wno-unused-function -Wno-deprecated-non-prototype \
               -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -I$(INCDIR) -I$(GOLDHEN_SDK)/include \
               '-DKZ_TITLE_ID="$(TITLE_ID)"' '-DKZ_VERSION="$(VERSION)"'
LDFLAGS     := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr \
               -L$(TOOLCHAIN)/lib $(LIBS) $(TOOLCHAIN)/lib/crt1.o

UNAME_RAW   := $(shell uname -s 2>/dev/null)
ifneq ($(filter MINGW% MSYS% CYGWIN%,$(UNAME_RAW)),)
    OS      := Windows_NT
endif

ifeq ($(OS),Windows_NT)
    CC      := clang
    LD      := ld.lld
    CDIR    := windows
    EXE     := .exe
else
    UNAME_S := $(shell uname -s)
    ifeq ($(UNAME_S),Darwin)
        CC  := /usr/local/opt/llvm/bin/clang
        LD  := /usr/local/opt/llvm/bin/ld.lld
        CDIR:= macos
    else
        CC  := clang
        LD  := ld.lld
        CDIR:= linux
    endif
    EXE     :=
endif
TOOLBIN     := $(TOOLCHAIN)/bin/$(CDIR)

.PHONY: all clean preview

all: $(CONTENT_ID).pkg

preview:
	powershell -NoProfile -File tools/preview.ps1

$(CONTENT_ID).pkg: pkg.gp4
	$(TOOLBIN)/PkgTool.Core$(EXE) pkg_build $< .

pkg.gp4: eboot.bin eboot2.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png $(LIBMODULES) $(ASSETS)
	$(TOOLBIN)/create-gp4$(EXE) -out $@ --content-id=$(CONTENT_ID) --files "$^"

eboot2.bin:
	powershell -NoProfile -ExecutionPolicy Bypass -File ps4/build_companion.ps1

sce_sys/param.sfo: Makefile
	$(TOOLBIN)/PkgTool.Core$(EXE) sfo_new $@
	$(TOOLBIN)/PkgTool.Core$(EXE) sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(TOOLBIN)/PkgTool.Core$(EXE) sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '0$(VERSION)'
	$(TOOLBIN)/PkgTool.Core$(EXE) sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 0
	$(TOOLBIN)/PkgTool.Core$(EXE) sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gdn'
	$(TOOLBIN)/PkgTool.Core$(EXE) sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(TOOLBIN)/PkgTool.Core$(EXE) sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(TOOLBIN)/PkgTool.Core$(EXE) sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(TOOLBIN)/PkgTool.Core$(EXE) sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(TOOLBIN)/PkgTool.Core$(EXE) sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(TOOLBIN)/PkgTool.Core$(EXE) sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '0$(VERSION)'

eboot.bin: $(OBJS) Makefile
	$(LD) $(OBJS) -o $(INTDIR)/kazumusic.elf $(LDFLAGS)
	$(TOOLBIN)/create-fself$(EXE) -in=$(INTDIR)/kazumusic.elf -out=$(INTDIR)/kazumusic.oelf --eboot "eboot.bin" --paid 0x3800000000000011

$(INTDIR)/main.o $(INTDIR)/remote.o $(INTDIR)/net.o $(INTDIR)/update.o: Makefile

# Nur die Zeichenroutinen: Befehle des PS4-Prozessors (Jaguar), am PC gemessen rund 10 % schneller
$(INTDIR)/ui.o $(INTDIR)/theme.o $(INTDIR)/emoji.o: CFLAGS += -O3 -march=btver2
$(INTDIR)/ui.o $(INTDIR)/theme.o $(INTDIR)/emoji.o: Makefile

$(INTDIR)/%.o: $(SRCDIR)/%.c $(wildcard $(INCDIR)/*.h) $(wildcard $(SRCDIR)/*.inc) | $(INTDIR)
	$(CC) $(CFLAGS) -o $@ $<

# ---- Hintergrund-Modul -------------------------------------------------
# 16-KB-Seiten wie bei Shell Companion (sonst ENOEXEC beim Laden in die Shell)
$(BGM_PRX): $(BGM_OBJS) $(BGM_CRT) Makefile
	$(LD) $(BGM_OBJS) $(BGM_CRT) -o $(INTDIR)/kazumusic_bgm.elf -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x \
	    -e _init --eh-frame-hdr -z max-page-size=0x4000 -z common-page-size=0x4000 \
	    --export-dynamic-symbol=plugin_load --export-dynamic-symbol=plugin_unload --export-dynamic-symbol=g_pluginName \
	    -L$(TOOLCHAIN)/lib $(BGM_LIBS)
	$(TOOLBIN)/create-fself$(EXE) -in=$(INTDIR)/kazumusic_bgm.elf -out=$(INTDIR)/kazumusic_bgm.oelf --lib=$@ --paid 0x3800000000000011

$(INTDIR)/bgm_obj/%.o: $(SRCDIR)/%.c $(wildcard $(INCDIR)/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DKZ_BGM_MODULE "-DKZ_THREAD_STACK=(512 * 1024)" -o $@ $<

$(BGM_CRT): $(GOLDHEN_SDK)/crt/crtprx.c
	@mkdir -p $(dir $@)
	$(CC) -target x86_64-pc-linux-gnu -ffreestanding -nostdlib -fno-builtin -fPIC \
	    -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -c $< -o $@

$(INTDIR):
	mkdir -p $(INTDIR)

clean:
	rm -rf $(INTDIR) eboot.bin eboot2.bin $(BGM_PRX) pkg.gp4 sce_sys/param.sfo $(CONTENT_ID).pkg
