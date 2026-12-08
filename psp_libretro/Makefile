CORE ?= snes9x2005
VERSION ?= v0.1.0

PSPRA_SRCS = main_libretro_psp.c \
             psp_osk.c \
             ../core/src/pspra_config.c \
             ../core/src/pspra_net.c \
             ../core/src/pspra_client.c

RCHEEVOS_SRCS = $(wildcard ../external/rcheevos/src/rhash/md5.c) \
                $(shell find ../external/rcheevos/src -name "*.c" \
                ! -path "*/rhash/*" \
                ! -path "*/libretro/*" \
                ! -name "rc_validate.c" \
                ! -name "rc_client_raintegration.c" \
                ! -name "rc_api_editor.c")

ifeq ($(CORE),snes9x2005)
BUILD_DIR = build/snes
TARGET = $(BUILD_DIR)/pspra_snes_libretro
PSP_EBOOT_TITLE = ZenithPSP

SNES9X_DIR = ../external/snes9x2005
SNES9X_CORE_DIR = $(SNES9X_DIR)/source

CORE_C_SRCS = \
    $(SNES9X_CORE_DIR)/c4.c \
    $(SNES9X_CORE_DIR)/c4emu.c \
    $(SNES9X_CORE_DIR)/cheats2.c \
    $(SNES9X_CORE_DIR)/cheats.c \
    $(SNES9X_CORE_DIR)/clip.c \
    $(SNES9X_CORE_DIR)/cpu.c \
    $(SNES9X_CORE_DIR)/cpuexec.c \
    $(SNES9X_CORE_DIR)/cpuops.c \
    $(SNES9X_CORE_DIR)/data.c \
    $(SNES9X_CORE_DIR)/dma.c \
    $(SNES9X_CORE_DIR)/dsp1.c \
    $(SNES9X_CORE_DIR)/fxemu.c \
    $(SNES9X_CORE_DIR)/fxinst.c \
    $(SNES9X_CORE_DIR)/gfx.c \
    $(SNES9X_CORE_DIR)/getset.c \
    $(SNES9X_CORE_DIR)/globals.c \
    $(SNES9X_CORE_DIR)/memmap.c \
    $(SNES9X_CORE_DIR)/obc1.c \
    $(SNES9X_CORE_DIR)/ppu.c \
    $(SNES9X_CORE_DIR)/sa1.c \
    $(SNES9X_CORE_DIR)/sa1cpu.c \
    $(SNES9X_CORE_DIR)/sdd1.c \
    $(SNES9X_CORE_DIR)/sdd1emu.c \
    $(SNES9X_CORE_DIR)/seta010.c \
    $(SNES9X_CORE_DIR)/seta011.c \
    $(SNES9X_CORE_DIR)/seta018.c \
    $(SNES9X_CORE_DIR)/seta.c \
    $(SNES9X_CORE_DIR)/spc7110.c \
    $(SNES9X_CORE_DIR)/spc7110dec.c \
    $(SNES9X_CORE_DIR)/srtc.c \
    $(SNES9X_CORE_DIR)/tile.c \
    $(SNES9X_CORE_DIR)/apu.c \
    $(SNES9X_CORE_DIR)/soundux.c \
    $(SNES9X_CORE_DIR)/spc700.c \
    $(SNES9X_DIR)/libretro.c
CORE_CC_SRCS =
CORE_S_SRCS =

CORE_INCDIR = $(SNES9X_CORE_DIR) \
              $(SNES9X_DIR) \
              $(SNES9X_DIR)/libretro-common/include

CORE_CFLAGS = -DCORE_SNES9X2005 \
              -UPSP \
              -DPSP_BGR555 \
              -DLOAD_FROM_MEMORY \
              -DLAGFIX \
              -DUSE_OLD_COLOUR_OPS

CORE_ASFLAGS =
CORE_LIBS =

else ifeq ($(CORE),gpsp)
BUILD_DIR = build/gba
TARGET = $(BUILD_DIR)/pspra_gba_libretro
PSP_EBOOT_TITLE = ZenithPSP

GPSP_DIR = ../external/gpsp
GPSP_COMM_DIR = $(GPSP_DIR)/libretro/libretro-common

CORE_C_SRCS = \
    $(GPSP_DIR)/main.c \
    $(GPSP_DIR)/gba_memory.c \
    $(GPSP_DIR)/savestate.c \
    $(GPSP_DIR)/input.c \
    $(GPSP_DIR)/sound.c \
    $(GPSP_DIR)/cheats.c \
    $(GPSP_DIR)/memmap.c \
    $(GPSP_DIR)/serial.c \
    $(GPSP_DIR)/gbp.c \
    $(GPSP_DIR)/rfu.c \
    $(GPSP_DIR)/serial_proto.c \
    $(GPSP_DIR)/libretro/libretro.c \
    $(GPSP_DIR)/gba_cc_lut.c \
    $(GPSP_DIR)/cpu_threaded.c \
    $(GPSP_COMM_DIR)/compat/compat_posix_string.c \
    $(GPSP_COMM_DIR)/compat/compat_strl.c \
    $(GPSP_COMM_DIR)/compat/fopen_utf8.c \
    $(GPSP_COMM_DIR)/encodings/encoding_utf.c \
    $(GPSP_COMM_DIR)/file/file_path.c \
    $(GPSP_COMM_DIR)/file/file_path_io.c \
    $(GPSP_COMM_DIR)/streams/file_stream.c \
    $(GPSP_COMM_DIR)/string/stdstring.c \
    $(GPSP_COMM_DIR)/time/rtime.c \
    $(GPSP_COMM_DIR)/vfs/vfs_implementation.c

CORE_CC_SRCS = \
    $(GPSP_DIR)/video.cc \
    $(GPSP_DIR)/cpu.cc

CORE_S_SRCS = \
    $(GPSP_DIR)/bios_data.S \
    $(GPSP_DIR)/mips/mips_stub.S

CORE_INCDIR = $(GPSP_DIR)/libretro \
              $(GPSP_COMM_DIR)/include \
              $(GPSP_DIR)

CORE_CFLAGS = -DCORE_GPSP \
              -DPSP \
              -DHAVE_DYNAREC \
              -DMIPS_ARCH \
              -DMIPS_HAS_R2_INSTS \
              -DSMALL_TRANSLATION_CACHE \
              -DROM_BUFFER_SIZE=32 \
              -DUSE_XBGR1555_FORMAT \
              -DHAVE_STRINGS_H \
              -DHAVE_STDINT_H \
              -DHAVE_INTTYPES_H \
              -D__LIBRETRO__ \
              -DINLINE=inline \
              -mfp32 -mgp32 -mlong32 -mabi=eabi \
              -falign-functions=32 -falign-loops -falign-labels -falign-jumps

CORE_ASFLAGS = -Wa,-I$(GPSP_DIR)
CORE_LIBS = -lm

else ifeq ($(CORE),unified)
BUILD_DIR = build/unified
TARGET = $(BUILD_DIR)/pspra_unified_libretro
PSP_EBOOT_TITLE = ZenithPSP

CORE_C_SRCS =
CORE_CC_SRCS =
CORE_S_SRCS =

CORE_INCDIR = ../external/snes9x2005/libretro-common/include

CORE_CFLAGS = -DCORE_UNIFIED
CORE_ASFLAGS =
CORE_LIBS =

else
$(error Unsupported CORE '$(CORE)'. Expected 'snes9x2005', 'gpsp', or 'unified')
endif

$(shell mkdir -p $(BUILD_DIR))
OBJ_DIR = $(BUILD_DIR)/obj

ALL_C_SRCS  = $(PSPRA_SRCS) $(RCHEEVOS_SRCS) $(CORE_C_SRCS)
ALL_CC_SRCS = $(CORE_CC_SRCS)
ALL_S_SRCS  = $(CORE_S_SRCS)

OBJS = $(patsubst %.c,$(OBJ_DIR)/%.o,$(subst ../,,$(ALL_C_SRCS))) \
       $(patsubst %.cc,$(OBJ_DIR)/%.o,$(subst ../,,$(ALL_CC_SRCS))) \
       $(patsubst %.S,$(OBJ_DIR)/%.o,$(subst ../,,$(ALL_S_SRCS)))

INCDIR = ../core/include \
         ../external/bearssl/inc \
         ../external/rcheevos/include \
         ../external/rcheevos/src \
         ../external/rcheevos/src/client \
         ../external/rcheevos/src/util \
         ../external/rcheevos/src/rapi \
         ../external/rcheevos/src/rcheevos \
         $(CORE_INCDIR)

CFLAGS = -O3 -G0 -march=allegrex -fomit-frame-pointer -ffast-math -funroll-loops -finline-functions -fno-builtin -ffunction-sections \
         -DNDEBUG \
         -Wall -Wextra \
         -Wno-unused-parameter \
         -Wno-unused-variable \
         -Wno-unused-function \
         -Wno-sign-compare \
         -Wno-implicit-fallthrough \
         -Wno-incompatible-pointer-types \
         -Wno-format \
         -Wno-strict-aliasing \
         -Wno-char-subscripts \
         -Wno-array-bounds \
         -fno-strict-overflow \
         $(CORE_CFLAGS)

CXXFLAGS = -fno-exceptions -fno-rtti
ASFLAGS = $(CORE_ASFLAGS)
LDFLAGS = -Wl,--gc-sections

BUILD_PRX = 1
BEARSSL_LIB = ../external/bearssl/libbearssl.a
LIBS = $(CORE_LIBS) $(BEARSSL_LIB) -lpsputility -lpsprtc -lpspnet_resolver -lpspgu -lpspge -lpspdisplay -lpsppower -lpspaudio -lpspkubridge -lpspsystemctrl_user

PSP_EBOOT = $(BUILD_DIR)/EBOOT.PBP
PSP_EBOOT_SFO = $(BUILD_DIR)/PARAM.SFO
ifneq ($(wildcard assets/ICON0.PNG),)
PSP_EBOOT_ICON = assets/ICON0.PNG
endif
ifneq ($(wildcard assets/PIC1.PNG),)
PSP_EBOOT_PIC1 = assets/PIC1.PNG
endif
EXTRA_CLEAN = psp_home_ctrl_bin.h home_prx/psp_home_ctrl.prx home_prx/psp_home_ctrl.elf home_prx/psp_home_ctrl.o
EXTRA_TARGETS = $(PSP_EBOOT)
ifeq ($(CORE),unified)
EXTRA_TARGETS += $(BUILD_DIR)/cores/snes9x2005.prx $(BUILD_DIR)/cores/gpsp.prx
EXTRA_CLEAN += $(BUILD_DIR)/cores/snes9x2005.prx $(BUILD_DIR)/cores/gpsp.prx \
               $(BUILD_DIR)/cores/snes9x2005.elf $(BUILD_DIR)/cores/gpsp.elf \
               $(shell find $(BUILD_DIR)/cores -name "*.o" 2>/dev/null)
endif

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak

ifeq ($(CORE),unified)
$(BUILD_DIR)/cores/snes9x2005.prx:
	$(MAKE) -f Makefile.core_prx CORE_PLUGIN=snes9x2005

$(BUILD_DIR)/cores/gpsp.prx:
	$(MAKE) -f Makefile.core_prx CORE_PLUGIN=gpsp
endif

.PHONY: unified release
unified:
	$(MAKE) CORE=unified

RELEASE_STAGING = release_staging
RELEASE_APP_DIR = $(RELEASE_STAGING)/PSP/GAME/ZenithPSP
RELEASE_ZIP = ../ZenithPSP-$(VERSION)-Unified.zip

release:
	$(MAKE) CORE=unified clean && $(MAKE) CORE=unified
	rm -rf $(RELEASE_STAGING) $(RELEASE_ZIP)
	mkdir -p $(RELEASE_APP_DIR)/cores $(RELEASE_APP_DIR)/roms $(RELEASE_APP_DIR)/saves $(RELEASE_APP_DIR)/system $(RELEASE_APP_DIR)/licenses
	cp build/unified/EBOOT.PBP $(RELEASE_APP_DIR)/EBOOT.PBP
	cp build/unified/cores/snes9x2005.prx $(RELEASE_APP_DIR)/cores/snes9x2005.prx
	cp build/unified/cores/gpsp.prx $(RELEASE_APP_DIR)/cores/gpsp.prx
	cp ../config.ini.example $(RELEASE_APP_DIR)/config.ini.example
	cp ../README.md $(RELEASE_APP_DIR)/README.md
	cp ../LICENSE $(RELEASE_APP_DIR)/LICENSE
	cp ../external/bearssl/LICENSE.txt $(RELEASE_APP_DIR)/licenses/BearSSL-LICENSE.txt
	cp ../external/gpsp/COPYING $(RELEASE_APP_DIR)/licenses/gpSP-COPYING.txt
	cp ../external/snes9x2005/copyright $(RELEASE_APP_DIR)/licenses/snes9x2005-copyright.txt
	cp ../external/rcheevos/LICENSE $(RELEASE_APP_DIR)/licenses/rcheevos-LICENSE.txt
	printf "Place your SNES (.sfc, .smc) and GBA (.gba) ROM files in this folder.\n" > $(RELEASE_APP_DIR)/roms/PUT_ROMS_HERE.txt
	printf "Battery saves (.srm) and save states (.state0 - .state9) are stored in this folder.\n" > $(RELEASE_APP_DIR)/saves/SAVES_STORED_HERE.txt
	printf "Optional: place gba_bios.bin here if you prefer the original GBA BIOS over gpSP's built-in open-source BIOS.\n" > $(RELEASE_APP_DIR)/system/OPTIONAL_GBA_BIOS_HERE.txt
	cd $(RELEASE_STAGING) && zip -r ../$(RELEASE_ZIP) PSP
	rm -rf $(RELEASE_STAGING)

$(BEARSSL_LIB):
	$(MAKE) -C ../external/bearssl -f Makefile.psp

$(OBJ_DIR)/core/src/pspra_net.o: $(BEARSSL_LIB)

psp_home_ctrl_bin.h: home_prx/psp_home_ctrl.c home_prx/Makefile
	$(MAKE) -C home_prx
	bin2c home_prx/psp_home_ctrl.prx psp_home_ctrl_bin.h psp_home_ctrl_prx

$(OBJ_DIR)/main_libretro_psp.o: main_libretro_psp.c psp_home_ctrl_bin.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/%.o: ../%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/%.o: ../%.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(OBJ_DIR)/%.o: ../%.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

%.prx: %.elf
	psp-fixup-imports $<
	psp-prxgen $< $@
