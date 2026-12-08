#include <pspkernel.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspctrl.h>
#include <psputility.h>
#include <psppower.h>
#include <pspaudio.h>
#include <pspiofilemgr.h>
#include <pspimpose.h>
#include <pspnet.h>
#include <pspnet_inet.h>
#include <pspnet_resolver.h>
#include <pspnet_apctl.h>
#include <kubridge.h>
#include <systemctrl.h>

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <stdbool.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <libretro.h>

#include "pspra_config.h"
#include "pspra_net.h"
#include "pspra_client.h"
#include "psp_osk.h"
#include "psp_home_ctrl_bin.h"
#if defined(CORE_UNIFIED)
#include "pspra_core_api.h"
#endif

enum CoreKind {
    CORE_KIND_SNES = 0,
    CORE_KIND_GBA  = 1
};

#if defined(CORE_UNIFIED)
PSP_MODULE_INFO("ZenithPSP", 0, 0, 1);
#define CORE_HEAP_KB           (-1)
#define CORE_HEAP_THRESHOLD_KB (10 * 1024)
#define CORE_WIFI_BANNER       "SNES & GBA"
#define CORE_ROM_EXT_DESC      ".sfc, .smc, or .gba"
#define CORE_DEFAULT_W         256
#define CORE_DEFAULT_H         224
#define CORE_DEFAULT_AR        (4.0f / 3.0f)
#define MAX_AUDIO_SAMPLES      704
#elif defined(CORE_GPSP)
PSP_MODULE_INFO("ZenithPSP", 0, 0, 1);
#define CORE_HEAP_KB           (-1)
#define CORE_HEAP_THRESHOLD_KB (4 * 1024)
#define CORE_WIFI_BANNER       "GBA"
#define CORE_ROM_EXT_DESC      ".gba"
#define CORE_DEFAULT_W         240
#define CORE_DEFAULT_H         160
#define CORE_DEFAULT_AR        (3.0f / 2.0f)
#define MAX_AUDIO_SAMPLES      704
#else
PSP_MODULE_INFO("ZenithPSP", 0, 0, 1);
#define CORE_HEAP_KB           (20 * 1024)
#define CORE_HEAP_THRESHOLD_KB (4 * 1024)
#define CORE_WIFI_BANNER       "SNES"
#define CORE_ROM_EXT_DESC      ".sfc or .smc"
#define CORE_DEFAULT_W         256
#define CORE_DEFAULT_H         224
#define CORE_DEFAULT_AR        (4.0f / 3.0f)
#define MAX_AUDIO_SAMPLES      512
#endif

PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);
PSP_MAIN_THREAD_STACK_SIZE_KB(256);
PSP_HEAP_SIZE_KB(CORE_HEAP_KB);
PSP_HEAP_THRESHOLD_SIZE_KB(CORE_HEAP_THRESHOLD_KB);

#define PSP_SCREEN_WIDTH  480
#define PSP_SCREEN_HEIGHT 272
#define PSP_VRAM_STRIDE   512
#define PSP_VRAM_BASE     ((uint16_t *)0x44000000)

#define SYSTEM_DIR_PATH   "system"
#define SAVE_DIR_PATH     "saves"
#define PSP_AUDIO_RATE    44100
#define MAX_MEM_DESCS     16

#define EXIT_COMBO_MASK   (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER | PSP_CTRL_START | PSP_CTRL_SELECT)

static volatile int g_running = 1;
static volatile int g_system_suspending = 0;
static volatile int g_system_resumed = 0;
static int g_close_content_requested = 0;
static int g_in_gameplay = 0;
static int g_button_layout = 0; // 0 = Cross/Circle (Standard), 1 = Square/Cross (Ergonomic/GBA)
static SceCtrlData g_pad;
static int16_t g_joypad_mask = 0;
static int g_av_enable = 1 | 2; // Bit 0: Video, Bit 1: Audio
static enum retro_pixel_format g_pixel_format = RETRO_PIXEL_FORMAT_0RGB1555;

#if defined(CORE_UNIFIED)
static enum CoreKind g_active_core = CORE_KIND_SNES;
static SceUID g_core_modid = -1;
static pspra_core_api_t g_core_api;

#define core_retro_set_environment        g_core_api.retro_set_environment
#define core_retro_set_video_refresh      g_core_api.retro_set_video_refresh
#define core_retro_set_audio_sample       g_core_api.retro_set_audio_sample
#define core_retro_set_audio_sample_batch g_core_api.retro_set_audio_sample_batch
#define core_retro_set_input_poll         g_core_api.retro_set_input_poll
#define core_retro_set_input_state        g_core_api.retro_set_input_state
#define core_retro_init                   g_core_api.retro_init
#define core_retro_deinit                 g_core_api.retro_deinit
#define core_retro_get_system_info        g_core_api.retro_get_system_info
#define core_retro_get_system_av_info     g_core_api.retro_get_system_av_info
#define core_retro_load_game              g_core_api.retro_load_game
#define core_retro_unload_game            g_core_api.retro_unload_game
#define core_retro_run                    g_core_api.retro_run
#define core_retro_get_memory_data        g_core_api.retro_get_memory_data
#define core_retro_get_memory_size        g_core_api.retro_get_memory_size

__attribute__((noinline))
static uint32_t host_gp_read(void) {
    uint32_t gp;
    __asm__ volatile("move %0, $28" : "=r"(gp));
    return gp;
}

__attribute__((noinline))
static void host_gp_write(uint32_t gp) {
    __asm__ volatile("move $28, %0" : : "r"(gp) : "memory");
}

__attribute__((noinline))
static size_t core_serialize_size(void) {
    if (!g_core_api.retro_serialize_size) {
        return 0;
    }
    uint32_t saved_gp = host_gp_read();
    size_t ret = g_core_api.retro_serialize_size();
    host_gp_write(saved_gp);
    return ret;
}

__attribute__((noinline))
static bool core_serialize(void *data, size_t size) {
    if (!g_core_api.retro_serialize) {
        return false;
    }
    uint32_t saved_gp = host_gp_read();
    bool ret = g_core_api.retro_serialize(data, size);
    host_gp_write(saved_gp);
    return ret;
}

__attribute__((noinline))
static bool core_unserialize(const void *data, size_t size) {
    if (!g_core_api.retro_unserialize) {
        return false;
    }
    uint32_t saved_gp = host_gp_read();
    bool ret = g_core_api.retro_unserialize(data, size);
    host_gp_write(saved_gp);
    return ret;
}

__attribute__((noinline))
static void core_unload_game(void) {
    if (!g_core_api.retro_unload_game) {
        return;
    }
    uint32_t saved_gp = host_gp_read();
    g_core_api.retro_unload_game();
    host_gp_write(saved_gp);
}

__attribute__((noinline))
static void core_deinit(void) {
    if (!g_core_api.retro_deinit) {
        return;
    }
    uint32_t saved_gp = host_gp_read();
    g_core_api.retro_deinit();
    host_gp_write(saved_gp);
}
#else
#if defined(CORE_GPSP)
static const enum CoreKind g_active_core = CORE_KIND_GBA;
#else
static const enum CoreKind g_active_core = CORE_KIND_SNES;
#endif
#define core_retro_set_environment        retro_set_environment
#define core_retro_set_video_refresh      retro_set_video_refresh
#define core_retro_set_audio_sample       retro_set_audio_sample
#define core_retro_set_audio_sample_batch retro_set_audio_sample_batch
#define core_retro_set_input_poll         retro_set_input_poll
#define core_retro_set_input_state        retro_set_input_state
#define core_retro_init                   retro_init
#define core_retro_deinit                 retro_deinit
#define core_retro_get_system_info        retro_get_system_info
#define core_retro_get_system_av_info     retro_get_system_av_info
#define core_retro_load_game              retro_load_game
#define core_retro_unload_game            retro_unload_game
#define core_retro_run                    retro_run
#define core_retro_get_memory_data        retro_get_memory_data
#define core_retro_get_memory_size        retro_get_memory_size
#define core_serialize_size               retro_serialize_size
#define core_serialize                    retro_serialize
#define core_unserialize                  retro_unserialize
#define core_unload_game                  retro_unload_game
#define core_deinit                       retro_deinit
#endif

static const char *active_core_short_name(void) {
    return (g_active_core == CORE_KIND_GBA) ? "GBA" : "SNES";
}

static const char *active_core_display_name(void) {
#if defined(CORE_UNIFIED)
    return "ZenithPSP Libretro Frontend (SNES & GBA)";
#else
    return (g_active_core == CORE_KIND_GBA)
               ? "ZenithPSP Libretro GBA Frontend (gpSP)"
               : "ZenithPSP Libretro SNES Frontend (Snes9x 2005)";
#endif
}

static const char *active_core_menu_title(void) {
    return (g_active_core == CORE_KIND_GBA)
               ? "ZenithPSP GBA - HOME MENU"
               : "ZenithPSP SNES - HOME MENU";
}

static const char *active_core_aspect_label(void) {
    return (g_active_core == CORE_KIND_GBA) ? "3:2 (Aspect)" : "4:3 (Aspect)";
}

static int active_audio_samples(void) {
    return (g_active_core == CORE_KIND_GBA) ? 704 : 512;
}

static int g_audio_ch = -1;
static int g_audio_buf_idx = 0;
static int16_t __attribute__((aligned(64))) g_audio_buf[2][MAX_AUDIO_SAMPLES * 2];
#if defined(CORE_GPSP) || defined(CORE_UNIFIED)
#define AUDIO_RING_FRAMES 4096
static int16_t g_audio_ring[AUDIO_RING_FRAMES * 2];
static volatile uint32_t g_audio_ring_read = 0;
static volatile uint32_t g_audio_ring_write = 0;
static uint32_t g_audio_resample_phase = 0;
static uint32_t g_core_sample_rate = 65536;
#endif

static struct retro_memory_descriptor g_mem_descs[MAX_MEM_DESCS];
static unsigned g_num_mem_descs = 0;

static uint8_t *g_sram_ptr = NULL;
static size_t   g_sram_size = 0;
static uint32_t g_sram_checksum = 0;
static char     g_sram_path[256] = {0};
static char     g_rom_basename[220] = {0};
static int      g_sram_osd_frames = 0;

static int      g_state_slot = 0;
static char     g_status_toast[64] = {0};
static int      g_status_toast_frames = 0;
static char     g_menu_status_msg[64] = {0};
static int      g_menu_status_is_error = 0;

// ============================================================================
// PSP GU HARDWARE SCALER & VRAM TRIPLE-BUFFER / TEXTURE STATE
// ============================================================================
// EDRAM (2 MB: 0x44000000..0x441FFFFF) layout:
//   0x000000..0x043FFF : Framebuffer 0 (512x272x16bpp = 0x44000)
//   0x044000..0x087FFF : Framebuffer 1 (512x272x16bpp = 0x44000)
//   0x088000..0x0CBFFF : Framebuffer 2 (512x272x16bpp = 0x44000)
//   0x0CC000..0x14BFFF : Game texture  (512x512x16bpp = 0x80000)
//   0x150000..0x1D7FFF : Offscreen pspDebugScreen (512x272x32bpp = 0x88000)
#define PSP_FB_SIZE_BYTES               0x44000u
#define PSP_TEX_VRAM_ADDR               ((void *)0x440CC000)
#define PSP_DEBUG_OFFSCREEN_VRAM_OFFSET 0x150000

static unsigned int __attribute__((aligned(16))) gu_list[4096];
static const uintptr_t g_fb_offsets[3] = {
    0x00000u,
    PSP_FB_SIZE_BYTES,
    PSP_FB_SIZE_BYTES * 2u
};
static int g_fb_idx = 0;
static void *g_draw_buffer_rel = (void *)0;
static int g_frame_pending_swap = 0;
static int g_video_scale = 1;     // 0 = 1:1, 1 = Native Aspect (Default), 2 = Fullscreen (16:9)
static int g_bilinear_filter = 1; // 0 = Nearest, 1 = Bilinear (Default)
static int g_show_fps = 0;        // 0 = Off (Default), 1 = On
static int g_clear_frames = 3;    // Clear all triple-buffers after layout/menu changes
static int g_current_fps = 0;
static uint32_t g_fps_frame_count = 0;
static uint32_t g_fps_last_us = 0;
static unsigned g_last_tex_w = CORE_DEFAULT_W;
static unsigned g_last_tex_h = CORE_DEFAULT_H;
static float g_core_aspect_ratio = CORE_DEFAULT_AR;

struct GuVertex {
    unsigned short u, v;
    short x, y, z;
};

// ============================================================================
// COMPACT 8x8 ASCII BITMAP FONT (0x20 .. 0x7E) FOR OSD NOTIFICATION BANNER
// ============================================================================
static const uint8_t g_font8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00}, // '!'
    {0x6C,0x6C,0x24,0x00,0x00,0x00,0x00,0x00}, // '"'
    {0x6C,0x6C,0xFE,0x6C,0xFE,0x6C,0x6C,0x00}, // '#'
    {0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00}, // '$'
    {0x00,0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00}, // '%'
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00}, // '&'
    {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00}, // '''
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, // '('
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00}, // ')'
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, // '*'
    {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00}, // '+'
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, // ','
    {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00}, // '-'
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, // '.'
    {0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00}, // '/'
    {0x7C,0xC6,0xCE,0xDE,0xF6,0xE6,0x7C,0x00}, // '0'
    {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00}, // '1'
    {0x7C,0xC6,0x06,0x1C,0x30,0x66,0xFE,0x00}, // '2'
    {0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00}, // '3'
    {0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x1E,0x00}, // '4'
    {0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00}, // '5'
    {0x38,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00}, // '6'
    {0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00}, // '7'
    {0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00}, // '8'
    {0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00}, // '9'
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, // ':'
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30}, // ';'
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, // '<'
    {0x00,0x00,0x7E,0x00,0x00,0x7E,0x00,0x00}, // '='
    {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00}, // '>'
    {0x7C,0xC6,0x0C,0x18,0x18,0x00,0x18,0x00}, // '?'
    {0x7C,0xC6,0xDE,0xDE,0xDE,0xC0,0x78,0x00}, // '@'
    {0x38,0x6C,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, // 'A'
    {0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00}, // 'B'
    {0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00}, // 'C'
    {0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00}, // 'D'
    {0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00}, // 'E'
    {0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00}, // 'F'
    {0x3C,0x66,0xC0,0xC0,0xCE,0x66,0x3E,0x00}, // 'G'
    {0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, // 'H'
    {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'I'
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}, // 'J'
    {0xE6,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00}, // 'K'
    {0xF0,0x60,0x60,0x60,0x62,0x66,0xFE,0x00}, // 'L'
    {0xC6,0xEE,0xFE,0xFE,0xD6,0xC6,0xC6,0x00}, // 'M'
    {0xC6,0xE6,0xF6,0xDE,0xCE,0xC6,0xC6,0x00}, // 'N'
    {0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, // 'O'
    {0xFC,0x66,0x66,0x7C,0x60,0x60,0xF0,0x00}, // 'P'
    {0x7C,0xC6,0xC6,0xC6,0xD6,0xDE,0x7C,0x06}, // 'Q'
    {0xFC,0x66,0x66,0x7C,0x6C,0x66,0xE6,0x00}, // 'R'
    {0x7C,0xC6,0x60,0x38,0x0C,0xC6,0x7C,0x00}, // 'S'
    {0x7E,0x7E,0x5A,0x18,0x18,0x18,0x3C,0x00}, // 'T'
    {0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, // 'U'
    {0xC6,0xC6,0xC6,0xC6,0xC6,0x6C,0x38,0x00}, // 'V'
    {0xC6,0xC6,0xD6,0xFE,0xFE,0xEE,0xC6,0x00}, // 'W'
    {0xC6,0xC6,0x6C,0x38,0x6C,0xC6,0xC6,0x00}, // 'X'
    {0x66,0x66,0x66,0x3C,0x18,0x18,0x3C,0x00}, // 'Y'
    {0xFE,0xC6,0x8C,0x18,0x32,0x66,0xFE,0x00}, // 'Z'
    {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00}, // '['
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00}, // '\'
    {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00}, // ']'
    {0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00}, // '^'
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}, // '_'
    {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00}, // '`'
    {0x00,0x00,0x78,0x0C,0x7C,0xCC,0x76,0x00}, // 'a'
    {0xE0,0x60,0x7C,0x66,0x66,0x66,0xDC,0x00}, // 'b'
    {0x00,0x00,0x7C,0xC6,0xC0,0xC6,0x7C,0x00}, // 'c'
    {0x1C,0x0C,0x7C,0xCC,0xCC,0xCC,0x76,0x00}, // 'd'
    {0x00,0x00,0x7C,0xC6,0xFE,0xC0,0x7C,0x00}, // 'e'
    {0x3C,0x66,0x60,0xF8,0x60,0x60,0xF0,0x00}, // 'f'
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0xF8}, // 'g'
    {0xE0,0x60,0x6C,0x76,0x66,0x66,0xE6,0x00}, // 'h'
    {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00}, // 'i'
    {0x06,0x00,0x06,0x06,0x06,0x66,0x66,0x3C}, // 'j'
    {0xE0,0x60,0x66,0x6C,0x78,0x6C,0xE6,0x00}, // 'k'
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'l'
    {0x00,0x00,0xEC,0xFE,0xD6,0xD6,0xD6,0x00}, // 'm'
    {0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x00}, // 'n'
    {0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0x00}, // 'o'
    {0x00,0x00,0xDC,0x66,0x66,0x7C,0x60,0xF0}, // 'p'
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x1E}, // 'q'
    {0x00,0x00,0xDC,0x76,0x60,0x60,0xF0,0x00}, // 'r'
    {0x00,0x00,0x7E,0xC0,0x7C,0x06,0xFC,0x00}, // 's'
    {0x30,0x30,0xFC,0x30,0x30,0x36,0x1C,0x00}, // 't'
    {0x00,0x00,0xCC,0xCC,0xCC,0xCC,0x76,0x00}, // 'u'
    {0x00,0x00,0xC6,0xC6,0xC6,0x6C,0x38,0x00}, // 'v'
    {0x00,0x00,0xC6,0xD6,0xFE,0xFE,0x6C,0x00}, // 'w'
    {0x00,0x00,0xC6,0x6C,0x38,0x6C,0xC6,0x00}, // 'x'
    {0x00,0x00,0xC6,0xC6,0xC6,0x7E,0x06,0xFC}, // 'y'
    {0x00,0x00,0xFE,0x8C,0x18,0x32,0xFE,0x00}, // 'z'
    {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00}, // '{'
    {0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00}, // '|'
    {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00}, // '}'
    {0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00}  // '~'
};

static void osd_draw_char(uint16_t *vram, int x, int y, char c, uint16_t color) {
    if (c < 0x20 || c > 0x7E) {
        c = '?';
    }
    const uint8_t *glyph = g_font8x8[(int)(c - 0x20)];
    for (int row = 0; row < 8; row++) {
        int py = y + row;
        if (py < 0 || py >= PSP_SCREEN_HEIGHT) continue;
        uint8_t bits = glyph[row];
        uint16_t *dst = &vram[py * PSP_VRAM_STRIDE];
        for (int col = 0; col < 8; col++) {
            if (bits & (0x80 >> col)) {
                int px = x + col;
                if (px >= 0 && px < PSP_SCREEN_WIDTH) {
                    dst[px] = color;
                }
            }
        }
    }
}

static void vram_fill_rect(uint16_t *vram, int x, int y, int w, int h, uint16_t color) {
    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > PSP_SCREEN_WIDTH) ? PSP_SCREEN_WIDTH : (x + w);
    int y1 = (y + h > PSP_SCREEN_HEIGHT) ? PSP_SCREEN_HEIGHT : (y + h);
    for (int py = y0; py < y1; py++) {
        uint16_t *row = &vram[py * PSP_VRAM_STRIDE];
        for (int px = x0; px < x1; px++) {
            row[px] = color;
        }
    }
}

static void vram_draw_rect_border(uint16_t *vram, int x, int y, int w, int h, uint16_t color) {
    vram_fill_rect(vram, x, y, w, 1, color);
    vram_fill_rect(vram, x, y + h - 1, w, 1, color);
    vram_fill_rect(vram, x, y, 1, h, color);
    vram_fill_rect(vram, x + w - 1, y, 1, h, color);
}

static void vram_draw_text(uint16_t *vram, int x, int y, const char *text, uint16_t color) {
    int cx = x;
    for (const char *p = text; *p != '\0' && (cx + 8) <= PSP_SCREEN_WIDTH; p++) {
        osd_draw_char(vram, cx, y, *p, color);
        cx += 8;
    }
}

static void vram_dim_screen(uint16_t *vram) {
    for (int y = 0; y < PSP_SCREEN_HEIGHT; y++) {
        uint32_t *row32 = (uint32_t *)&vram[y * PSP_VRAM_STRIDE];
        for (int x = 0; x < (PSP_SCREEN_WIDTH / 2); x++) {
            row32[x] = (row32[x] >> 1) & 0x7BEF7BEFu;
        }
    }
}

static void osd_draw_banner(uint16_t *vram, const char *text) {
    // Dark background bar across y = 0..16 with a gold bottom accent line
    const uint16_t bg_color     = 0x2082; // Dark blue-grey in BGR565
    const uint16_t border_color = 0x06BF; // Gold accent in BGR565
    const uint16_t text_color   = 0x07FF; // Bright yellow/gold in BGR565

    vram_fill_rect(vram, 0, 0, PSP_SCREEN_WIDTH, 16, bg_color);
    vram_fill_rect(vram, 0, 16, PSP_SCREEN_WIDTH, 1, border_color);
    vram_draw_text(vram, 6, 4, text, text_color);
}

static void osd_clear_banner(uint16_t *vram) {
    for (int y = 0; y <= 16; y++) {
        memset(&vram[y * PSP_VRAM_STRIDE], 0, PSP_SCREEN_WIDTH * sizeof(uint16_t));
    }
}

// ============================================================================
// 1. BATTERY-BACKED SRAM PERSISTENCE & PSP EXIT CALLBACK (HOME BUTTON)
// ============================================================================
static uint32_t compute_sram_checksum(const uint8_t *data, size_t size) {
    if (!data || size == 0) {
        return 0;
    }
    uint32_t hash = 2166136261u;
    size_t words = size >> 2;
    const uint32_t *wptr = (const uint32_t *)data;
    for (size_t i = 0; i < words; i++) {
        hash ^= wptr[i];
        hash *= 16777619u;
    }
    for (size_t i = (words << 2); i < size; i++) {
        hash ^= data[i];
        hash *= 16777619u;
    }
    return hash;
}

static void extract_rom_basename(const char *rom_path, char *out_name, size_t max_len) {
    if (!rom_path || !out_name || max_len == 0) {
        return;
    }

    const char *base = strrchr(rom_path, '/');
    base = base ? (base + 1) : rom_path;

    strncpy(out_name, base, max_len - 1);
    out_name[max_len - 1] = '\0';

    char *dot = strrchr(out_name, '.');
    if (dot) {
        *dot = '\0';
    }
}

static void build_sram_path(const char *rom_path, char *out_sram_path, size_t max_len) {
    char name_no_ext[220];
    extract_rom_basename(rom_path, name_no_ext, sizeof(name_no_ext));
    snprintf(out_sram_path, max_len, "%s/%s.srm", SAVE_DIR_PATH, name_no_ext);
}

static void set_status_toast(const char *msg, int is_error) {
    if (!msg) {
        return;
    }
    snprintf(g_menu_status_msg, sizeof(g_menu_status_msg), "%s", msg);
    g_menu_status_is_error = is_error ? 1 : 0;
    snprintf(g_status_toast, sizeof(g_status_toast), "%s", msg);
    g_status_toast_frames = 180;
}

static void build_state_path(int slot, char *out_state_path, size_t max_len) {
    snprintf(out_state_path, max_len, "%s/%s.state%d",
             SAVE_DIR_PATH, g_rom_basename, slot);
}

static int save_state_slot(int slot) {
    sceIoMkdir(SAVE_DIR_PATH, 0777);

    size_t state_size = core_serialize_size();
    if (state_size == 0) {
        set_status_toast("Save State not supported by core", 1);
        return 0;
    }

    void *buf = malloc(state_size);
    if (!buf) {
        set_status_toast("Save State failed: Out of memory", 1);
        return 0;
    }

    if (!core_serialize(buf, state_size)) {
        free(buf);
        set_status_toast("Save State serialization failed", 1);
        return 0;
    }

    char state_path[256];
    build_state_path(slot, state_path, sizeof(state_path));

    FILE *fp = fopen(state_path, "wb");
    if (!fp) {
        free(buf);
        set_status_toast("Failed to open state file for write", 1);
        return 0;
    }

    size_t written = fwrite(buf, 1, state_size, fp);
    fclose(fp);
    free(buf);

    if (written != state_size) {
        set_status_toast("Failed to write Save State to disk", 1);
        return 0;
    }

    char msg[64];
    snprintf(msg, sizeof(msg), "Saved State Slot %d", slot);
    set_status_toast(msg, 0);
    return 1;
}

static int load_state_slot(int slot) {
    if (pspra_config_get()->hardcore_mode || pspra_is_hardcore_enabled()) {
        set_status_toast("Blocked: Load State disabled in Hardcore Mode!", 1);
        return 0;
    }

    size_t expected_size = core_serialize_size();
    if (expected_size == 0) {
        set_status_toast("Save State not supported by core", 1);
        return 0;
    }

    char state_path[256];
    build_state_path(slot, state_path, sizeof(state_path));

    FILE *fp = fopen(state_path, "rb");
    if (!fp) {
        char msg[64];
        snprintf(msg, sizeof(msg), "State Slot %d is empty", slot);
        set_status_toast(msg, 1);
        return 0;
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        set_status_toast("Failed to read Save State size", 1);
        return 0;
    }
    long file_size = ftell(fp);
    if (fseek(fp, 0, SEEK_SET) != 0 || file_size != (long)expected_size) {
        fclose(fp);
        char msg[64];
        snprintf(msg, sizeof(msg), "State Slot %d size mismatch", slot);
        set_status_toast(msg, 1);
        return 0;
    }

    void *buf = malloc(expected_size);
    if (!buf) {
        fclose(fp);
        set_status_toast("Load State failed: Out of memory", 1);
        return 0;
    }

    size_t read_bytes = fread(buf, 1, expected_size, fp);
    fclose(fp);
    if (read_bytes != expected_size) {
        free(buf);
        set_status_toast("Failed to read Save State data", 1);
        return 0;
    }

    bool ok = core_unserialize(buf, expected_size);
    free(buf);
    if (!ok) {
        set_status_toast("Failed to restore Save State", 1);
        return 0;
    }

    pspra_reset();

    char msg[64];
    snprintf(msg, sizeof(msg), "Loaded State Slot %d", slot);
    set_status_toast(msg, 0);
    return 1;
}

static void load_sram_from_disk(const char *sram_path) {
    g_sram_ptr = (uint8_t *)core_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    g_sram_size = core_retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);

    if (g_sram_ptr == NULL || g_sram_size == 0 || sram_path == NULL || sram_path[0] == '\0') {
        return;
    }

    FILE *fp = fopen(sram_path, "rb");
    if (fp) {
        size_t read_bytes = fread(g_sram_ptr, 1, g_sram_size, fp);
        fclose(fp);
        if (!g_in_gameplay) {
            pspDebugScreenPrintf("[SRAM] Loaded %u bytes from %s\n",
                                 (unsigned int)read_bytes, sram_path);
        }
    }
    g_sram_checksum = compute_sram_checksum(g_sram_ptr, g_sram_size);
}

static int save_sram_to_disk(const char *sram_path) {
    if (g_sram_ptr == NULL || g_sram_size == 0 || sram_path == NULL || sram_path[0] == '\0') {
        return 0;
    }

    FILE *fp = fopen(sram_path, "wb");
    if (!fp) {
        return 0;
    }
    size_t written = fwrite(g_sram_ptr, 1, g_sram_size, fp);
    fclose(fp);
    g_sram_checksum = compute_sram_checksum(g_sram_ptr, g_sram_size);
    return (written == g_sram_size) ? 1 : 0;
}

static int exit_callback(int arg1, int arg2, void *common) {
    (void)arg1; (void)arg2; (void)common;
    save_sram_to_disk(g_sram_path);
    g_running = 0;
    return 0;
}

static int power_callback(int unknown, int pwrflags, void *common) {
    (void)unknown;
    (void)common;
    if (pwrflags & (PSP_POWER_CB_POWER_SWITCH | PSP_POWER_CB_STANDBY | PSP_POWER_CB_SUSPENDING)) {
        g_system_suspending = 1;
    }
    if (pwrflags & PSP_POWER_CB_RESUME_COMPLETE) {
        g_system_suspending = 0;
        g_system_resumed = 1;
    }
    return 0;
}

static int callback_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    int power_cb_id = sceKernelCreateCallback("Power Callback", power_callback, NULL);
    scePowerRegisterCallback(0, power_cb_id);
    sceKernelSleepThreadCB();
    return 0;
}

static int setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, 0);
    }
    return thid;
}

// ============================================================================
// 1A. KERNEL HOME BUTTON BRIDGE (BYPASSES NATIVE EXIT POPUP IN GAMEPLAY)
// ============================================================================
#define SCE_CTRL_PEEK_BUFFER_POSITIVE_NID 0x3A622550u
#define HOME_CTRL_PRX_PATH "psp_home_ctrl.prx"

enum HomeCtrlMode {
    HOME_MODE_NONE = 0,
    HOME_MODE_KUCALL = 1,
    HOME_MODE_PRX = 2
};

static enum HomeCtrlMode g_home_mode = HOME_MODE_NONE;
static uint32_t g_k_ctrl_peek_fn = 0;
static SceUID g_home_prx_modid = -1;
static volatile uint32_t g_kernel_buttons = 0;

static int is_psp_stub_linked(const void *fn_ptr) {
    const uint32_t *insns = (const uint32_t *)fn_ptr;
    // Unresolved weak stubs begin with 0x00000000 (nop) followed by the NID.
    return (insns != NULL && insns[0] != 0x00000000u);
}

static int write_embedded_home_prx(const char *path) {
    SceUID fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) {
        return 0;
    }
    int written = sceIoWrite(fd, psp_home_ctrl_prx, (int)size_psp_home_ctrl_prx);
    sceIoClose(fd);
    return (written == (int)size_psp_home_ctrl_prx) ? 1 : 0;
}

static void psp_home_ctrl_init(void) {
    if (g_home_mode != HOME_MODE_NONE) {
        return;
    }

    // Path A: Direct kernel sceCtrlPeekBufferPositive via kuKernelCall (ARK-4 / Adrenaline)
    if (is_psp_stub_linked((const void *)sctrlHENFindFunction) &&
        is_psp_stub_linked((const void *)kuKernelCall)) {
        uint32_t fn = sctrlHENFindFunction("sceController_Service", "sceCtrl_driver",
                                           SCE_CTRL_PEEK_BUFFER_POSITIVE_NID);
        if (fn == 0) {
            fn = sctrlHENFindFunction("sceController_Service", "sceCtrl",
                                      SCE_CTRL_PEEK_BUFFER_POSITIVE_NID);
        }
        if (fn != 0) {
            SceCtrlData test_pad;
            struct KernelCallArg args;
            memset(&test_pad, 0, sizeof(test_pad));
            memset(&args, 0, sizeof(args));
            args.arg1 = (uint32_t)&test_pad;
            args.arg2 = 1;
            if (kuKernelCall((void *)fn, &args) >= 0 && (int)args.ret1 >= 0) {
                g_k_ctrl_peek_fn = fn;
                g_home_mode = HOME_MODE_KUCALL;
            }
        }
    }

    // Path B: Fallback kernel helper PRX via kuKernelLoadModule (PRO / ME / M33)
    if (g_home_mode == HOME_MODE_NONE &&
        is_psp_stub_linked((const void *)kuKernelLoadModule)) {
        SceUID modid = kuKernelLoadModule(HOME_CTRL_PRX_PATH, 0, NULL);
        if (modid < 0 && write_embedded_home_prx(HOME_CTRL_PRX_PATH)) {
            modid = kuKernelLoadModule(HOME_CTRL_PRX_PATH, 0, NULL);
        }
        if (modid >= 0) {
            volatile uint32_t *btn_ptr = &g_kernel_buttons;
            int status = 0;
            if (sceKernelStartModule(modid, sizeof(btn_ptr), &btn_ptr, &status, NULL) >= 0) {
                g_home_prx_modid = modid;
                g_home_mode = HOME_MODE_PRX;
            } else {
                sceKernelUnloadModule(modid);
            }
        }
    }

    if (g_home_mode != HOME_MODE_NONE) {
        // Suppress Sony's built-in "Do you want to quit?" dialog so HOME opens our menu
        sceImposeSetHomePopup(0);
    }
}

static void psp_home_ctrl_shutdown(void) {
    if (g_home_mode != HOME_MODE_NONE) {
        sceImposeSetHomePopup(1);
    }
    if (g_home_prx_modid >= 0) {
        int status = 0;
        sceKernelStopModule(g_home_prx_modid, 0, NULL, &status, NULL);
        sceKernelUnloadModule(g_home_prx_modid);
        g_home_prx_modid = -1;
    }
    g_home_mode = HOME_MODE_NONE;
    g_k_ctrl_peek_fn = 0;
}

static uint32_t read_buttons_with_home(void) {
    if (g_home_mode == HOME_MODE_KUCALL && g_k_ctrl_peek_fn != 0) {
        SceCtrlData kpad;
        struct KernelCallArg args;
        memset(&kpad, 0, sizeof(kpad));
        memset(&args, 0, sizeof(args));
        args.arg1 = (uint32_t)&kpad;
        args.arg2 = 1;
        if (kuKernelCall((void *)g_k_ctrl_peek_fn, &args) >= 0) {
            return kpad.Buttons;
        }
    } else if (g_home_mode == HOME_MODE_PRX) {
        return g_kernel_buttons;
    }

    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    sceCtrlPeekBufferPositive(&pad, 1);
    return pad.Buttons;
}

// ============================================================================
// 1B. INTERACTIVE ON-SCREEN ROM FILE SELECTOR
// ============================================================================
#define MAX_ROM_FILES 256

static char g_rom_list[MAX_ROM_FILES][256];
static char g_rom_paths[MAX_ROM_FILES][256];
static enum CoreKind g_rom_kinds[MAX_ROM_FILES];

// Returns 1 if supported (and sets *out_kind), 0 otherwise
static int classify_rom_extension(const char *filename, enum CoreKind *out_kind) {
    if (!filename) {
        return 0;
    }
    const char *dot = strrchr(filename, '.');
    if (!dot) {
        return 0;
    }
#if defined(CORE_UNIFIED)
    if (strcasecmp(dot, ".sfc") == 0 || strcasecmp(dot, ".smc") == 0) {
        if (out_kind) *out_kind = CORE_KIND_SNES;
        return 1;
    }
    if (strcasecmp(dot, ".gba") == 0) {
        if (out_kind) *out_kind = CORE_KIND_GBA;
        return 1;
    }
    return 0;
#elif defined(CORE_GPSP)
    if (strcasecmp(dot, ".gba") == 0) {
        if (out_kind) *out_kind = CORE_KIND_GBA;
        return 1;
    }
    return 0;
#else
    if (strcasecmp(dot, ".sfc") == 0 || strcasecmp(dot, ".smc") == 0) {
        if (out_kind) *out_kind = CORE_KIND_SNES;
        return 1;
    }
    return 0;
#endif
}

static void scan_rom_directory_append(const char *dir_path, int add_dir_prefix,
                                      int recurse_depth, int *io_count) {
    if (!io_count || *io_count >= MAX_ROM_FILES) {
        return;
    }

    SceUID dfd = sceIoDopen(dir_path);
    if (dfd < 0) {
        return;
    }

    SceIoDirent entry;
    memset(&entry, 0, sizeof(entry));

    while (*io_count < MAX_ROM_FILES && sceIoDread(dfd, &entry) > 0) {
        if (entry.d_name[0] == '.') {
            memset(&entry, 0, sizeof(entry));
            continue;
        }
        if (FIO_S_ISDIR(entry.d_stat.st_mode)) {
            if (recurse_depth > 0) {
                char sub_path[256];
                if (add_dir_prefix) {
                    snprintf(sub_path, sizeof(sub_path), "%s/%s", dir_path, entry.d_name);
                } else {
                    snprintf(sub_path, sizeof(sub_path), "%s", entry.d_name);
                }
                scan_rom_directory_append(sub_path, 1, recurse_depth - 1, io_count);
            }
            memset(&entry, 0, sizeof(entry));
            continue;
        }
        enum CoreKind kind = CORE_KIND_SNES;
        if (classify_rom_extension(entry.d_name, &kind)) {
            int idx = *io_count;
            g_rom_kinds[idx] = kind;
            strncpy(g_rom_list[idx], entry.d_name, sizeof(g_rom_list[idx]) - 1);
            g_rom_list[idx][sizeof(g_rom_list[idx]) - 1] = '\0';

            if (add_dir_prefix) {
                snprintf(g_rom_paths[idx], sizeof(g_rom_paths[idx]),
                         "%s/%s", dir_path, entry.d_name);
            } else {
                strncpy(g_rom_paths[idx], entry.d_name, sizeof(g_rom_paths[idx]) - 1);
                g_rom_paths[idx][sizeof(g_rom_paths[idx]) - 1] = '\0';
            }
            (*io_count)++;
        }
        memset(&entry, 0, sizeof(entry));
    }

    sceIoDclose(dfd);
}

// Returns 1 if a ROM was selected (path written to out_path), 0 if user chose to exit
static int g_active_wifi_profile = 1;
static int psp_network_settings_menu(int *wifi_connected);
static int psp_account_setup_menu(int *wifi_connected);

static int select_rom_file(char *out_path, size_t max_len,
                           enum CoreKind *out_kind, int *wifi_connected) {
    sceIoMkdir("roms", 0777);

    int count = 0;
    const char *scanned_location = "./roms/";
    scan_rom_directory_append("roms", 1, 1, &count);
    int roms_dir_count = count;
    scan_rom_directory_append(".", 0, 0, &count);
    if (roms_dir_count == 0 && count > 0) {
        scanned_location = "./";
    } else if (roms_dir_count > 0 && count > roms_dir_count) {
        scanned_location = "./roms/ & ./";
    }

    SceCtrlData pad, old_pad;
    sceCtrlReadBufferPositive(&old_pad, 1);

    int selected = 0;
    const int max_visible = 16;

    while (g_running) {
        const pspra_config_t *cfg = pspra_config_get();
        int is_online = (wifi_connected && *wifi_connected) ? 1 : 0;
        int pending_unlocks = pspra_net_get_pending_unlock_count();

        pspDebugScreenClear();
        pspDebugScreenSetXY(0, 0);
        pspDebugScreenPrintf("==================================================================\n");
        pspDebugScreenPrintf("  ZenithPSP %s  |  Games Library\n", CORE_WIFI_BANNER);
        pspDebugScreenPrintf("==================================================================\n");
        if (pspra_config_has_valid_credentials()) {
            const char *mode_tag = cfg->hardcore_mode ? "HARDCORE" : "SOFTCORE";
            if (pending_unlocks > 0) {
                pspDebugScreenPrintf("  Account: %s [%s] | Pending Sync: %d\n",
                                     cfg->username, mode_tag, pending_unlocks);
            } else {
                pspDebugScreenPrintf("  Account: %s [%s]\n", cfg->username, mode_tag);
            }
        } else {
            pspDebugScreenPrintf("  Account: Not configured (press SELECT for Account Setup)\n");
        }
        if (is_online) {
            pspDebugScreenPrintf("  Wi-Fi:   Connected (Profile #%d)\n", g_active_wifi_profile);
        } else {
            pspDebugScreenPrintf("  Wi-Fi:   Offline (cached games earn Softcore achievements)\n");
        }
        if (pspra_config_is_proxy_active()) {
            pspDebugScreenPrintf("  Method:  HTTP Proxy (%s:%d)\n", cfg->proxy_ip, cfg->proxy_port);
        } else {
            pspDebugScreenPrintf("  Method:  Direct HTTPS (TLS 1.2 - No PC required)\n");
        }
        pspDebugScreenPrintf("------------------------------------------------------------------\n");

        if (count == 0) {
            pspDebugScreenPrintf("  No %s ROM files found in ./ or ./roms/\n\n", CORE_ROM_EXT_DESC);
            pspDebugScreenPrintf("  Copy your ROM files to the 'roms' folder and restart.\n");
        } else {
            pspDebugScreenPrintf("  Games in %s (%d found):\n", scanned_location, count);

            int start_idx = 0;
            if (count > max_visible) {
                start_idx = selected - (max_visible / 2);
                if (start_idx < 0) {
                    start_idx = 0;
                }
                if (start_idx + max_visible > count) {
                    start_idx = count - max_visible;
                }
            }
            int end_idx = start_idx + max_visible;
            if (end_idx > count) {
                end_idx = count;
            }

            for (int i = start_idx; i < end_idx; i++) {
#if defined(CORE_UNIFIED)
                const char *tag = (g_rom_kinds[i] == CORE_KIND_GBA) ? "[GBA] " : "[SNES]";
                pspDebugScreenPrintf("  %s %s %s\n", (i == selected) ? ">" : " ", tag, g_rom_list[i]);
#else
                pspDebugScreenPrintf("  %s %s\n", (i == selected) ? ">" : " ", g_rom_list[i]);
#endif
            }
        }

        pspDebugScreenSetXY(0, 26);
        pspDebugScreenPrintf("------------------------------------------------------------------\n");
        pspDebugScreenPrintf("  [UP/DOWN]  Select Game           [X]        Launch Selected Game\n");
        pspDebugScreenPrintf("  [SELECT]   Account & Wi-Fi Setup [TRIANGLE] Network & Proxy\n");
        pspDebugScreenPrintf("  [START]    Exit to XMB\n");

        while (g_running) {
            sceCtrlReadBufferPositive(&pad, 1);
            unsigned int pressed = pad.Buttons & ~old_pad.Buttons;
            old_pad = pad;

            if (count > 0 && (pressed & PSP_CTRL_UP)) {
                selected = (selected - 1 + count) % count;
                break;
            }
            if (count > 0 && (pressed & PSP_CTRL_DOWN)) {
                selected = (selected + 1) % count;
                break;
            }
            if (count > 0 && (pressed & PSP_CTRL_CROSS)) {
                strncpy(out_path, g_rom_paths[selected], max_len - 1);
                out_path[max_len - 1] = '\0';
                if (out_kind) {
                    *out_kind = g_rom_kinds[selected];
                }
                return 1;
            }
            if (pressed & PSP_CTRL_SELECT) {
                if (psp_account_setup_menu(wifi_connected) < 0) {
                    return 0;
                }
                sceCtrlReadBufferPositive(&old_pad, 1);
                break;
            }
            if (pressed & PSP_CTRL_TRIANGLE) {
                if (psp_network_settings_menu(wifi_connected) < 0) {
                    return 0;
                }
                sceCtrlReadBufferPositive(&old_pad, 1);
                break;
            }
            if (pressed & PSP_CTRL_START) {
                return 0;
            }
            sceDisplayWaitVblankStart();
        }
    }

    return 0;
}

// ============================================================================
// 2. PSP WI-FI INITIALIZATION & INTERACTIVE SELECTION MENU
// ============================================================================
#define MAX_WIFI_PROFILES 20

typedef struct {
    int id;
    char name[128];
    char ssid[128];
} WifiProfile;

static int g_apctl_handler_id = -1;
static int g_wifi_initialized = 0;

enum WifiResumeState {
    WIFI_RESUME_IDLE = 0,
    WIFI_RESUME_WAIT_HARDWARE,
    WIFI_RESUME_CONNECTING
};

static enum WifiResumeState g_wifi_resume_state = WIFI_RESUME_IDLE;
static uint32_t g_wifi_resume_start_us = 0;

static void apctl_event_handler(int oldState, int newState, int event, int error, void *pArg) {
    (void)pArg;
    if (error != 0 && !g_in_gameplay) {
        pspDebugScreenPrintf("[Net] Apctl Error: 0x%08X (state %d -> %d, event %d)\n",
                             (unsigned int)error, oldState, newState, event);
    }
}

static int psp_wifi_init(void) {
    int err;

    if (g_wifi_initialized) {
        return 1;
    }

    pspDebugScreenPrintf("[Net] Loading PSP network modules...\n");
    err = sceUtilityLoadModule(PSP_MODULE_NET_COMMON);
    if (err < 0) {
        pspDebugScreenPrintf("[Net] Error loading NET_COMMON: 0x%08X\n", (unsigned int)err);
        return 0;
    }

    err = sceUtilityLoadModule(PSP_MODULE_NET_INET);
    if (err < 0) {
        pspDebugScreenPrintf("[Net] Error loading NET_INET: 0x%08X\n", (unsigned int)err);
        return 0;
    }

    err = sceNetInit(128 * 1024, 42, 0x4000, 42, 0x4000);
    if (err < 0) {
        pspDebugScreenPrintf("[Net] sceNetInit failed: 0x%08X\n", (unsigned int)err);
        return 0;
    }

    err = sceNetInetInit();
    if (err < 0) {
        pspDebugScreenPrintf("[Net] sceNetInetInit failed: 0x%08X\n", (unsigned int)err);
        return 0;
    }

    err = sceNetResolverInit();
    if (err < 0) {
        pspDebugScreenPrintf("[Net] sceNetResolverInit failed: 0x%08X\n", (unsigned int)err);
        return 0;
    }

    err = sceNetApctlInit(0x8000, 48);
    if (err < 0) {
        pspDebugScreenPrintf("[Net] sceNetApctlInit failed: 0x%08X\n", (unsigned int)err);
        return 0;
    }

    g_apctl_handler_id = sceNetApctlAddHandler(apctl_event_handler, NULL);
    g_wifi_initialized = 1;
    return 1;
}

static int psp_wifi_connect_profile(const WifiProfile *profile) {
    int err;

    int cur_state = 0;
    if (sceNetApctlGetState(&cur_state) == 0 && cur_state != PSP_NET_APCTL_STATE_DISCONNECTED) {
        sceNetApctlDisconnect();
        for (int i = 0; i < 40 && g_running; i++) {
            if (sceNetApctlGetState(&cur_state) == 0 && cur_state == PSP_NET_APCTL_STATE_DISCONNECTED) {
                break;
            }
            sceKernelDelayThread(50 * 1000);
        }
    }

    pspDebugScreenPrintf("\n[Net] Connecting to Profile #%d: '%s' (SSID: '%s')...\n",
                         profile->id, profile->name, profile->ssid);

    err = sceNetApctlConnect(profile->id);
    if (err < 0) {
        pspDebugScreenPrintf("[Net] sceNetApctlConnect failed: 0x%08X\n", (unsigned int)err);
        return 0;
    }

    int last_state = -1;
    int timeout_ticks = 0;
    while (g_running) {
        int state = 0;
        err = sceNetApctlGetState(&state);
        if (err < 0) {
            pspDebugScreenPrintf("[Net] sceNetApctlGetState error: 0x%08X\n", (unsigned int)err);
            return 0;
        }

        if (state != last_state) {
            pspDebugScreenPrintf("[Net] Connection state: %d / 4\n", state);

            if (state == PSP_NET_APCTL_STATE_DISCONNECTED && last_state > 0) {
                pspDebugScreenPrintf("[Net] Profile #%d ('%s') failed or is inactive.\n",
                                     profile->id, profile->ssid);
                return 0;
            }

            last_state = state;
            timeout_ticks = 0;
        }

        if (state == PSP_NET_APCTL_STATE_GOT_IP) {
            g_active_wifi_profile = profile->id;
            union SceNetApctlInfo info;
            if (sceNetApctlGetInfo(PSP_NET_APCTL_INFO_IP, &info) == 0) {
                pspDebugScreenPrintf("[Net] Connected! PSP IP: %s\n", info.ip);
            }
            return 1;
        }

        timeout_ticks++;
        if (timeout_ticks > 300) {
            pspDebugScreenPrintf("[Net] Connection timed out for '%s'.\n", profile->ssid);
            sceNetApctlDisconnect();
            return 0;
        }

        sceKernelDelayThread(50 * 1000);
    }

    return 0;
}

// Returns: 1 = connected, 0 = start offline, -1 = exit to XMB
static int psp_wifi_select_and_connect(void) {
    if (!psp_wifi_init()) {
        return 0;
    }

    WifiProfile profiles[MAX_WIFI_PROFILES];
    int count = 0;

    for (int id = 1; id <= MAX_WIFI_PROFILES; id++) {
        if (sceUtilityCheckNetParam(id) == 0) {
            netData name_data, ssid_data;
            memset(&name_data, 0, sizeof(name_data));
            memset(&ssid_data, 0, sizeof(ssid_data));
            sceUtilityGetNetParam(id, PSP_NETPARAM_NAME, &name_data);
            sceUtilityGetNetParam(id, PSP_NETPARAM_SSID, &ssid_data);

            profiles[count].id = id;
            memcpy(profiles[count].name, name_data.asString, sizeof(profiles[count].name) - 1);
            profiles[count].name[sizeof(profiles[count].name) - 1] = '\0';
            memcpy(profiles[count].ssid, ssid_data.asString, sizeof(profiles[count].ssid) - 1);
            profiles[count].ssid[sizeof(profiles[count].ssid) - 1] = '\0';
            count++;
        }
    }

    const pspra_config_t *cfg = pspra_config_get();

    if (count == 0) {
        pspDebugScreenPrintf("[Net] No saved Wi-Fi profiles enumerated; trying wifi_profile #%d from config.ini...\n",
                             cfg->wifi_profile);
        if (sceNetApctlConnect(cfg->wifi_profile) == 0) {
            WifiProfile fallback_prof;
            memset(&fallback_prof, 0, sizeof(fallback_prof));
            fallback_prof.id = cfg->wifi_profile;
            strncpy(fallback_prof.name, "Config Profile", sizeof(fallback_prof.name) - 1);
            strncpy(fallback_prof.ssid, "Default", sizeof(fallback_prof.ssid) - 1);
            if (psp_wifi_connect_profile(&fallback_prof)) {
                return 1;
            }
        }
        pspDebugScreenPrintf("[Net] Configure a network in PSP Settings -> Network Settings.\n");
        return 0;
    }

    int selected = 0;
    for (int i = 0; i < count; i++) {
        if (profiles[i].id == cfg->wifi_profile) {
            selected = i;
            break;
        }
    }

    SceCtrlData pad, old_pad;
    sceCtrlReadBufferPositive(&old_pad, 1);

    while (g_running) {
        pspDebugScreenClear();
        pspDebugScreenSetXY(0, 0);
        pspDebugScreenPrintf("==================================================================\n");
        pspDebugScreenPrintf("  ZenithPSP %s  |  Select Wi-Fi Network\n", CORE_WIFI_BANNER);
        pspDebugScreenPrintf("==================================================================\n");
        pspDebugScreenPrintf("  Pick a saved PSP Wi-Fi profile to connect online.\n");
        pspDebugScreenPrintf("  (Make sure the PSP physical WLAN switch is ON.)\n");
        pspDebugScreenPrintf("------------------------------------------------------------------\n");
        pspDebugScreenPrintf("  Saved Wi-Fi Profiles (%d found):\n\n", count);

        for (int i = 0; i < count; i++) {
            if (i == selected) {
                pspDebugScreenPrintf("  > [#%d] %s (SSID: %s)\n",
                                     profiles[i].id, profiles[i].name, profiles[i].ssid);
            } else {
                pspDebugScreenPrintf("    [#%d] %s (SSID: %s)\n",
                                     profiles[i].id, profiles[i].name, profiles[i].ssid);
            }
        }

        pspDebugScreenSetXY(0, 27);
        pspDebugScreenPrintf("------------------------------------------------------------------\n");
        pspDebugScreenPrintf("  [UP/DOWN] Select Profile   [X] Connect   [SQUARE] Auto-Scan\n");
        pspDebugScreenPrintf("  [O] Back to Settings       [START] Exit to XMB\n");

        int action = 0; // 1 = connect selected, 2 = auto-scan all
        while (g_running) {
            sceCtrlReadBufferPositive(&pad, 1);
            unsigned int pressed = pad.Buttons & ~old_pad.Buttons;
            old_pad = pad;

            if (pressed & PSP_CTRL_UP) {
                selected = (selected - 1 + count) % count;
                break;
            }
            if (pressed & PSP_CTRL_DOWN) {
                selected = (selected + 1) % count;
                break;
            }
            if (pressed & PSP_CTRL_CROSS) {
                action = 1;
                break;
            }
            if (pressed & PSP_CTRL_SQUARE) {
                action = 2;
                break;
            }
            if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE)) {
                return 0;
            }
            if (pressed & PSP_CTRL_START) {
                return -1;
            }
            sceDisplayWaitVblankStart();
        }

        if (action == 1) {
            if (psp_wifi_connect_profile(&profiles[selected])) {
                return 1;
            }
            pspDebugScreenPrintf("\nPress [X] to pick another network, [O] to go back, or [START] to exit.\n");
            while (g_running) {
                sceCtrlReadBufferPositive(&pad, 1);
                unsigned int pressed = pad.Buttons & ~old_pad.Buttons;
                old_pad = pad;
                if (pressed & (PSP_CTRL_CROSS | PSP_CTRL_SQUARE)) {
                    break;
                }
                if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE)) {
                    return 0;
                }
                if (pressed & PSP_CTRL_START) {
                    return -1;
                }
                sceDisplayWaitVblankStart();
            }
        } else if (action == 2) {
            pspDebugScreenPrintf("\n[Net] Auto-scanning all %d saved profiles...\n", count);
            for (int i = 0; i < count && g_running; i++) {
                if (psp_wifi_connect_profile(&profiles[i])) {
                    return 1;
                }
            }
            pspDebugScreenPrintf("\n[Net] None of the saved profiles connected.\n");
            pspDebugScreenPrintf("Press [X] to return to list, [O] to go back, or [START] to exit.\n");
            while (g_running) {
                sceCtrlReadBufferPositive(&pad, 1);
                unsigned int pressed = pad.Buttons & ~old_pad.Buttons;
                old_pad = pad;
                if (pressed & (PSP_CTRL_CROSS | PSP_CTRL_SQUARE)) {
                    break;
                }
                if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE)) {
                    return 0;
                }
                if (pressed & PSP_CTRL_START) {
                    return -1;
                }
                sceDisplayWaitVblankStart();
            }
        }
    }

    return -1;
}

// Returns: 0 = return to Games Library, -1 = exit to XMB
static int psp_network_settings_menu(int *wifi_connected) {
    SceCtrlData pad, old_pad;
    sceCtrlReadBufferPositive(&old_pad, 1);

    int selected = 0;
    const int num_items = 5;
    char status_notice[96] = "";

    while (g_running) {
        const pspra_config_t *cfg = pspra_config_get();
        int is_online = (wifi_connected && *wifi_connected) ? 1 : 0;
        int proxy_active = pspra_config_is_proxy_active();
        int pending_unlocks = pspra_net_get_pending_unlock_count();

        pspDebugScreenClear();
        pspDebugScreenSetXY(0, 0);
        pspDebugScreenPrintf("==================================================================\n");
        pspDebugScreenPrintf("  ZenithPSP %s  |  Network & Proxy Settings\n", CORE_WIFI_BANNER);
        pspDebugScreenPrintf("==================================================================\n");
        if (is_online) {
            pspDebugScreenPrintf("  Wi-Fi Status:  Connected (Profile #%d)\n", g_active_wifi_profile);
        } else {
            pspDebugScreenPrintf("  Wi-Fi Status:  Offline\n");
        }
        if (proxy_active) {
            pspDebugScreenPrintf("  Active Method: HTTP Proxy (%s:%d)\n", cfg->proxy_ip, cfg->proxy_port);
        } else {
            pspDebugScreenPrintf("  Active Method: Direct HTTPS (TLS 1.2)\n");
        }
        if (pspra_config_has_valid_credentials()) {
            pspDebugScreenPrintf("  RA Account:    %s [%s] | Pending Sync: %d\n",
                                 cfg->username,
                                 cfg->hardcore_mode ? "HARDCORE" : "SOFTCORE",
                                 pending_unlocks);
        } else {
            pspDebugScreenPrintf("  RA Account:    Not configured (press SELECT in ROM list)\n");
        }
        if (status_notice[0] != '\0') {
            pspDebugScreenPrintf("  >> %s\n", status_notice);
        }
        pspDebugScreenPrintf("------------------------------------------------------------------\n");
        pspDebugScreenPrintf("  Settings:\n\n");

        pspDebugScreenPrintf("  %s 1. Connect to Wi-Fi Network\n",
                             (selected == 0) ? ">" : " ");
        if (proxy_active) {
            pspDebugScreenPrintf("  %s 2. Switch to Direct HTTPS (Turn Proxy OFF)\n",
                                 (selected == 1) ? ">" : " ");
        } else if (cfg->proxy_ip[0] != '\0') {
            pspDebugScreenPrintf("  %s 2. Switch to HTTP Proxy (Turn Proxy ON - %s:%d)\n",
                                 (selected == 1) ? ">" : " ", cfg->proxy_ip, cfg->proxy_port);
        } else {
            pspDebugScreenPrintf("  %s 2. Switch to HTTP Proxy (No proxy_ip in config.ini)\n",
                                 (selected == 1) ? ">" : " ");
        }
        pspDebugScreenPrintf("  %s 3. Sync Pending Offline Unlocks (%d queued)\n",
                             (selected == 2) ? ">" : " ", pending_unlocks);
        pspDebugScreenPrintf("  %s 4. Disconnect Wi-Fi (Play Offline)\n",
                             (selected == 3) ? ">" : " ");
        pspDebugScreenPrintf("  %s 5. Back to Games Library\n",
                             (selected == 4) ? ">" : " ");

        pspDebugScreenSetXY(0, 19);
        pspDebugScreenPrintf("------------------------------------------------------------------\n");
        pspDebugScreenPrintf("  What this option does:\n");
        if (selected == 0) {
            pspDebugScreenPrintf("  Choose a saved PSP Wi-Fi profile to connect online, cache\n");
            pspDebugScreenPrintf("  game achievements, and auto-sync any pending offline unlocks.\n");
            if (!pspra_config_has_valid_credentials()) {
                pspDebugScreenPrintf("  Note: Add username & password in config.ini to log in.\n");
            }
        } else if (selected == 1) {
            if (proxy_active) {
                pspDebugScreenPrintf("  Turns HTTP Proxy OFF and switches to Direct HTTPS (TLS 1.2).\n");
                pspDebugScreenPrintf("  Connects straight to retroachievements.org with no PC needed.\n");
                pspDebugScreenPrintf("  (Currently using HTTP Proxy: %s:%d)\n",
                                     cfg->proxy_ip, cfg->proxy_port);
            } else if (cfg->proxy_ip[0] != '\0') {
                pspDebugScreenPrintf("  Turns HTTP Proxy ON and routes traffic via proxy.py on your PC\n");
                pspDebugScreenPrintf("  (%s:%d). Lighter on PSP CPU, but requires PC running.\n",
                                     cfg->proxy_ip, cfg->proxy_port);
                pspDebugScreenPrintf("  (Currently using Direct HTTPS TLS 1.2)\n");
            } else {
                pspDebugScreenPrintf("  HTTP Proxy routes traffic via proxy.py on your PC.\n");
                pspDebugScreenPrintf("  Set proxy_ip in config.ini first to enable this option.\n");
                pspDebugScreenPrintf("  (Currently using Direct HTTPS TLS 1.2)\n");
            }
        } else if (selected == 2) {
            pspDebugScreenPrintf("  Uploads queued Softcore achievements earned while offline\n");
            pspDebugScreenPrintf("  to retroachievements.org (requires an active Wi-Fi link).\n");
            pspDebugScreenPrintf("  Launch each game once online to cache it for offline play.\n");
        } else if (selected == 3) {
            pspDebugScreenPrintf("  Turns off Wi-Fi. Previously cached games still earn Softcore\n");
            pspDebugScreenPrintf("  achievements offline and queue them for your next Wi-Fi sync.\n");
        } else {
            pspDebugScreenPrintf("  Returns to the Games Library to choose and launch a game.\n");
        }

        pspDebugScreenSetXY(0, 27);
        pspDebugScreenPrintf("------------------------------------------------------------------\n");
        pspDebugScreenPrintf("  [UP/DOWN] Navigate   [X] Select / Toggle   [O] Back to Games\n");
        pspDebugScreenPrintf("  [START]   Exit to XMB\n");

        while (g_running) {
            sceCtrlReadBufferPositive(&pad, 1);
            unsigned int pressed = pad.Buttons & ~old_pad.Buttons;
            old_pad = pad;

            if (pressed & PSP_CTRL_UP) {
                selected = (selected - 1 + num_items) % num_items;
                break;
            }
            if (pressed & PSP_CTRL_DOWN) {
                selected = (selected + 1) % num_items;
                break;
            }
            if (pressed & PSP_CTRL_CIRCLE) {
                return 0;
            }
            if (pressed & PSP_CTRL_START) {
                return -1;
            }
            if (pressed & PSP_CTRL_CROSS) {
                if (selected == 0) {
                    int wifi_res = psp_wifi_select_and_connect();
                    if (wifi_res < 0) {
                        return -1;
                    }
                    if (wifi_res == 1) {
                        if (wifi_connected) {
                            *wifi_connected = 1;
                        }
                        if (g_active_wifi_profile != cfg->wifi_profile) {
                            pspra_config_set_wifi_profile(g_active_wifi_profile);
                            pspra_config_save("config.ini", NULL);
                        }
                        pspra_net_set_offline_mode(0);
                        int queued = pspra_net_get_pending_unlock_count();
                        if (queued > 0) {
                            pspDebugScreenPrintf("\n[OfflineSync] Syncing %d pending Softcore unlock(s)...\n", queued);
                            int synced = 0, failed = 0;
                            pspra_net_sync_pending_unlocks(&synced, &failed);
                            snprintf(status_notice, sizeof(status_notice),
                                     "Wi-Fi connected! Synced %d unlock(s) (%d pending).",
                                     synced, failed);
                        } else {
                            snprintf(status_notice, sizeof(status_notice),
                                     "Wi-Fi connected (Profile #%d)!", g_active_wifi_profile);
                        }
                    }
                    sceCtrlReadBufferPositive(&old_pad, 1);
                    break;
                } else if (selected == 1) {
                    if (proxy_active) {
                        pspra_config_set_use_proxy(0);
                        if (pspra_config_save("config.ini", NULL)) {
                            snprintf(status_notice, sizeof(status_notice),
                                     "Switched to Direct HTTPS (saved to config.ini)");
                        } else {
                            snprintf(status_notice, sizeof(status_notice),
                                     "Switched to Direct HTTPS (this session)");
                        }
                    } else if (cfg->proxy_ip[0] != '\0') {
                        pspra_config_set_use_proxy(1);
                        if (pspra_config_save("config.ini", NULL)) {
                            snprintf(status_notice, sizeof(status_notice),
                                     "Switched to HTTP Proxy %s:%d (saved)",
                                     cfg->proxy_ip, cfg->proxy_port);
                        } else {
                            snprintf(status_notice, sizeof(status_notice),
                                     "Switched to HTTP Proxy %s:%d (this session)",
                                     cfg->proxy_ip, cfg->proxy_port);
                        }
                    } else {
                        snprintf(status_notice, sizeof(status_notice),
                                 "Set proxy_ip in config.ini first to enable HTTP Proxy");
                    }
                    break;
                } else if (selected == 2) {
                    if (pending_unlocks == 0) {
                        snprintf(status_notice, sizeof(status_notice),
                                 "No pending offline unlocks to sync.");
                    } else if (!is_online) {
                        snprintf(status_notice, sizeof(status_notice),
                                 "Connect to Wi-Fi first to sync %d pending unlock(s).",
                                 pending_unlocks);
                    } else {
                        pspra_net_set_offline_mode(0);
                        int synced = 0, failed = 0;
                        pspra_net_sync_pending_unlocks(&synced, &failed);
                        snprintf(status_notice, sizeof(status_notice),
                                 "Synced %d unlock(s) (%d remaining).", synced, failed);
                    }
                    break;
                } else if (selected == 3) {
                    if (g_wifi_initialized) {
                        sceNetApctlDisconnect();
                    }
                    if (wifi_connected) {
                        *wifi_connected = 0;
                    }
                    snprintf(status_notice, sizeof(status_notice),
                             "Wi-Fi disconnected. Cached games will earn offline unlocks.");
                    break;
                } else {
                    return 0;
                }
            }
            sceDisplayWaitVblankStart();
        }
    }

    return -1;
}

static void format_wifi_profile_label(int profile_id, char *out_buf, size_t out_cap) {
    if (sceUtilityCheckNetParam(profile_id) == 0) {
        netData ssid_data;
        memset(&ssid_data, 0, sizeof(ssid_data));
        if (sceUtilityGetNetParam(profile_id, PSP_NETPARAM_SSID, &ssid_data) == 0 &&
            ssid_data.asString[0] != '\0') {
            snprintf(out_buf, out_cap, "#%d (%s)", profile_id, ssid_data.asString);
            return;
        }
        netData name_data;
        memset(&name_data, 0, sizeof(name_data));
        if (sceUtilityGetNetParam(profile_id, PSP_NETPARAM_NAME, &name_data) == 0 &&
            name_data.asString[0] != '\0') {
            snprintf(out_buf, out_cap, "#%d (%s)", profile_id, name_data.asString);
            return;
        }
        snprintf(out_buf, out_cap, "#%d (Saved)", profile_id);
    } else {
        snprintf(out_buf, out_cap, "#%d (Not configured)", profile_id);
    }
}

// Returns: 0 = return to Games Library, -1 = exit to XMB
static int psp_account_setup_menu(int *wifi_connected) {
    pspra_config_t edit_cfg = *pspra_config_get();
    if (edit_cfg.wifi_profile < 1 || edit_cfg.wifi_profile > 10) {
        edit_cfg.wifi_profile = 1;
    }

    SceCtrlData pad, old_pad;
    sceCtrlReadBufferPositive(&old_pad, 1);

    int selected = 0;
    const int num_items = 6;
    char status_notice[128] = "";

    while (g_running) {
        char wifi_label[80];
        format_wifi_profile_label(edit_cfg.wifi_profile, wifi_label, sizeof(wifi_label));
        int is_online = (wifi_connected && *wifi_connected) ? 1 : 0;

        pspDebugScreenClear();
        pspDebugScreenSetXY(0, 0);
        pspDebugScreenPrintf("==================================================================\n");
        pspDebugScreenPrintf("  ZenithPSP %s  |  RetroAchievements & Network Setup\n", CORE_WIFI_BANNER);
        pspDebugScreenPrintf("==================================================================\n");
        pspDebugScreenPrintf("  Wi-Fi Status:  %s", is_online ? "Connected" : "Offline");
        if (is_online) {
            pspDebugScreenPrintf(" (Profile #%d)\n", g_active_wifi_profile);
        } else {
            pspDebugScreenPrintf("\n");
        }
        if (pspra_config_is_proxy_active()) {
            pspDebugScreenPrintf("  TLS Method:    HTTP Proxy (%s:%d)\n",
                                 edit_cfg.proxy_ip, edit_cfg.proxy_port);
        } else {
            pspDebugScreenPrintf("  TLS Method:    Direct HTTPS (BearSSL TLS 1.2)\n");
        }
        if (status_notice[0] != '\0') {
            pspDebugScreenPrintf("  >> %s\n", status_notice);
        }
        pspDebugScreenPrintf("------------------------------------------------------------------\n");
        pspDebugScreenPrintf("  Account & Network Configuration:\n\n");

        pspDebugScreenPrintf("  %s 1. Username:      %s\n",
                             (selected == 0) ? ">" : " ",
                             (edit_cfg.username[0] != '\0') ? edit_cfg.username : "(Not set)");
        pspDebugScreenPrintf("  %s 2. Password:      %s\n",
                             (selected == 1) ? ">" : " ",
                             (edit_cfg.password[0] != '\0') ? "********" : "(Not set)");
        pspDebugScreenPrintf("  %s 3. Wi-Fi Profile: < %s >\n",
                             (selected == 2) ? ">" : " ",
                             wifi_label);
        pspDebugScreenPrintf("  %s 4. Hardcore Mode: < %s >\n",
                             (selected == 3) ? ">" : " ",
                             edit_cfg.hardcore_mode ? "ON" : "OFF");
        pspDebugScreenPrintf("  %s 5. Save & Test Login\n",
                             (selected == 4) ? ">" : " ");
        pspDebugScreenPrintf("  %s 6. Back to ROMs\n",
                             (selected == 5) ? ">" : " ");

        pspDebugScreenSetXY(0, 20);
        pspDebugScreenPrintf("------------------------------------------------------------------\n");
        if (selected == 0) {
            pspDebugScreenPrintf("  Press [X] to enter your RetroAchievements username via OSK.\n");
        } else if (selected == 1) {
            pspDebugScreenPrintf("  Press [X] to enter your RetroAchievements password via OSK.\n");
            pspDebugScreenPrintf("  (Stored locally in config.ini; masked on screen.)\n");
        } else if (selected == 2) {
            pspDebugScreenPrintf("  Press [LEFT/RIGHT] to choose a saved PSP Wi-Fi profile (1-10).\n");
            pspDebugScreenPrintf("  Configure networks in PSP XMB Settings -> Network Settings.\n");
        } else if (selected == 3) {
            pspDebugScreenPrintf("  Press [LEFT/RIGHT] or [X] to toggle Hardcore Mode (ON/OFF).\n");
            pspDebugScreenPrintf("  Hardcore mode disables Load State while active.\n");
        } else if (selected == 4) {
            pspDebugScreenPrintf("  Saves settings to config.ini, connects to the selected Wi-Fi\n");
            pspDebugScreenPrintf("  profile, and verifies RetroAchievements authentication live.\n");
        } else {
            pspDebugScreenPrintf("  Returns to the ROM browser.\n");
        }

        pspDebugScreenSetXY(0, 26);
        pspDebugScreenPrintf("------------------------------------------------------------------\n");
        pspDebugScreenPrintf("  [UP/DOWN] Navigate   [LEFT/RIGHT] Change   [X] Edit / Confirm\n");
        pspDebugScreenPrintf("  [O]       Back to ROMs                     [START] Exit to XMB\n");

        while (g_running) {
            sceCtrlReadBufferPositive(&pad, 1);
            unsigned int pressed = pad.Buttons & ~old_pad.Buttons;
            old_pad = pad;

            if (pressed & PSP_CTRL_UP) {
                selected = (selected - 1 + num_items) % num_items;
                break;
            }
            if (pressed & PSP_CTRL_DOWN) {
                selected = (selected + 1) % num_items;
                break;
            }
            if (pressed & PSP_CTRL_LEFT) {
                if (selected == 2) {
                    edit_cfg.wifi_profile = (edit_cfg.wifi_profile <= 1) ? 10 : (edit_cfg.wifi_profile - 1);
                    break;
                } else if (selected == 3) {
                    edit_cfg.hardcore_mode = !edit_cfg.hardcore_mode;
                    break;
                }
            }
            if (pressed & PSP_CTRL_RIGHT) {
                if (selected == 2) {
                    edit_cfg.wifi_profile = (edit_cfg.wifi_profile >= 10) ? 1 : (edit_cfg.wifi_profile + 1);
                    break;
                } else if (selected == 3) {
                    edit_cfg.hardcore_mode = !edit_cfg.hardcore_mode;
                    break;
                }
            }
            if (pressed & PSP_CTRL_CIRCLE) {
                return 0;
            }
            if (pressed & PSP_CTRL_START) {
                return -1;
            }
            if (pressed & PSP_CTRL_CROSS) {
                if (selected == 0) {
                    if (psp_osk_input("Enter RetroAchievements Username",
                                      edit_cfg.username,
                                      edit_cfg.username,
                                      sizeof(edit_cfg.username))) {
                        snprintf(status_notice, sizeof(status_notice),
                                 "Username updated (select Save & Test Login to save).");
                    }
                    sceCtrlReadBufferPositive(&old_pad, 1);
                    break;
                } else if (selected == 1) {
                    if (psp_osk_input("Enter RetroAchievements Password",
                                      edit_cfg.password,
                                      edit_cfg.password,
                                      sizeof(edit_cfg.password))) {
                        snprintf(status_notice, sizeof(status_notice),
                                 "Password updated (select Save & Test Login to save).");
                    }
                    sceCtrlReadBufferPositive(&old_pad, 1);
                    break;
                } else if (selected == 2) {
                    edit_cfg.wifi_profile = (edit_cfg.wifi_profile >= 10) ? 1 : (edit_cfg.wifi_profile + 1);
                    break;
                } else if (selected == 3) {
                    edit_cfg.hardcore_mode = !edit_cfg.hardcore_mode;
                    break;
                } else if (selected == 4) {
                    pspDebugScreenClear();
                    pspDebugScreenSetXY(0, 0);
                    pspDebugScreenPrintf("==================================================================\n");
                    pspDebugScreenPrintf("  ZenithPSP %s  |  Save & Test Login\n", CORE_WIFI_BANNER);
                    pspDebugScreenPrintf("==================================================================\n\n");

                    if (!pspra_config_save("config.ini", &edit_cfg)) {
                        snprintf(status_notice, sizeof(status_notice),
                                 "Error: Failed to write config.ini.");
                        break;
                    }
                    pspDebugScreenPrintf("  [1/3] Saved settings to config.ini.\n");

                    if (!pspra_config_has_valid_credentials()) {
                        snprintf(status_notice, sizeof(status_notice),
                                 "Saved config.ini. Enter username & password to test login.");
                        break;
                    }

                    pspDebugScreenPrintf("  [2/3] Initializing Wi-Fi (Profile #%d)...\n",
                                         edit_cfg.wifi_profile);
                    int connected = 0;
                    if (psp_wifi_init()) {
                        WifiProfile prof;
                        memset(&prof, 0, sizeof(prof));
                        prof.id = edit_cfg.wifi_profile;
                        if (sceUtilityCheckNetParam(prof.id) == 0) {
                            netData name_data, ssid_data;
                            memset(&name_data, 0, sizeof(name_data));
                            memset(&ssid_data, 0, sizeof(ssid_data));
                            sceUtilityGetNetParam(prof.id, PSP_NETPARAM_NAME, &name_data);
                            sceUtilityGetNetParam(prof.id, PSP_NETPARAM_SSID, &ssid_data);
                            memcpy(prof.name, name_data.asString, sizeof(prof.name) - 1);
                            memcpy(prof.ssid, ssid_data.asString, sizeof(prof.ssid) - 1);
                        } else {
                            strncpy(prof.name, "Profile", sizeof(prof.name) - 1);
                            strncpy(prof.ssid, "Unknown", sizeof(prof.ssid) - 1);
                        }
                        connected = psp_wifi_connect_profile(&prof);
                    }

                    if (wifi_connected) {
                        *wifi_connected = connected;
                    }

                    if (!connected) {
                        snprintf(status_notice, sizeof(status_notice),
                                 "Saved config.ini. Wi-Fi Profile #%d failed to connect.",
                                 edit_cfg.wifi_profile);
                        sceCtrlReadBufferPositive(&old_pad, 1);
                        break;
                    }

                    g_active_wifi_profile = edit_cfg.wifi_profile;
                    pspDebugScreenPrintf("\n  [3/3] Authenticating as '%s'...\n", edit_cfg.username);

                    char auth_status[128] = "";
                    int login_ok = pspra_test_login(edit_cfg.username, edit_cfg.password,
                                                    auth_status, sizeof(auth_status));
                    if (login_ok) {
                        int queued = pspra_net_get_pending_unlock_count();
                        if (queued > 0) {
                            int synced = 0, failed = 0;
                            pspra_net_sync_pending_unlocks(&synced, &failed);
                        }
                    }
                    snprintf(status_notice, sizeof(status_notice), "%s", auth_status);
                    sceCtrlReadBufferPositive(&old_pad, 1);
                    break;
                } else {
                    return 0;
                }
            }
            sceDisplayWaitVblankStart();
        }
    }

    return -1;
}

static void psp_wifi_shutdown(void) {
    if (!g_wifi_initialized) {
        return;
    }
    if (g_apctl_handler_id >= 0) {
        sceNetApctlDelHandler(g_apctl_handler_id);
        g_apctl_handler_id = -1;
    }
    sceNetApctlDisconnect();
    sceNetApctlTerm();
    sceNetResolverTerm();
    sceNetInetTerm();
    sceNetTerm();
    sceUtilityUnloadModule(PSP_MODULE_NET_INET);
    sceUtilityUnloadModule(PSP_MODULE_NET_COMMON);
    g_wifi_initialized = 0;
}

static void handle_system_resume_and_wifi(void) {
    if (g_system_resumed) {
        g_system_resumed = 0;
        // Re-assert 333/166 MHz CPU/Bus clock after waking from PSP Standby
        scePowerSetClockFrequency(333, 333, 166);
        if (g_wifi_initialized && pspra_config_has_valid_credentials()) {
            g_wifi_resume_state = WIFI_RESUME_WAIT_HARDWARE;
            g_wifi_resume_start_us = sceKernelGetSystemTimeLow();
        }
    }

    if (g_wifi_resume_state == WIFI_RESUME_WAIT_HARDWARE) {
        uint32_t elapsed_us = sceKernelGetSystemTimeLow() - g_wifi_resume_start_us;
        if (elapsed_us >= 500000u) {
            int ap_state = 0;
            if (sceNetApctlGetState(&ap_state) == 0 &&
                ap_state == PSP_NET_APCTL_STATE_DISCONNECTED) {
                const pspra_config_t *cfg = pspra_config_get();
                int profile_id = (g_active_wifi_profile > 0)
                                     ? g_active_wifi_profile
                                     : cfg->wifi_profile;
                if (sceNetApctlConnect(profile_id) >= 0) {
                    set_status_toast("Wi-Fi Reconnecting...", 0);
                    g_wifi_resume_state = WIFI_RESUME_CONNECTING;
                    g_wifi_resume_start_us = sceKernelGetSystemTimeLow();
                } else {
                    g_wifi_resume_state = WIFI_RESUME_IDLE;
                }
            } else {
                g_wifi_resume_state = WIFI_RESUME_IDLE;
            }
        }
    } else if (g_wifi_resume_state == WIFI_RESUME_CONNECTING) {
        int ap_state = 0;
        if (sceNetApctlGetState(&ap_state) == 0 &&
            ap_state == PSP_NET_APCTL_STATE_GOT_IP) {
            set_status_toast("Wi-Fi Restored", 0);
            g_wifi_resume_state = WIFI_RESUME_IDLE;
        } else {
            uint32_t elapsed_us = sceKernelGetSystemTimeLow() - g_wifi_resume_start_us;
            if (elapsed_us >= 15000000u) {
                g_wifi_resume_state = WIFI_RESUME_IDLE;
            }
        }
    }
}

// ============================================================================
// 3. LIBRETRO FRONTEND CALLBACKS
// ============================================================================
static void retro_log_printf(enum retro_log_level level, const char *fmt, ...) {
    (void)level;
    if (g_in_gameplay) {
        return;
    }
    char buf[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    pspDebugScreenPrintf("[Core] %s", buf);
}

static bool environment_cb(unsigned cmd, void *data) {
    switch (cmd) {
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: {
            struct retro_log_callback *cb = (struct retro_log_callback *)data;
            if (cb) {
                cb->log = retro_log_printf;
                return true;
            }
            return false;
        }

        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
            const enum retro_pixel_format *fmt = (const enum retro_pixel_format *)data;
            if (!fmt) {
                return false;
            }
            if (*fmt == RETRO_PIXEL_FORMAT_RGB565 || *fmt == RETRO_PIXEL_FORMAT_0RGB1555) {
                g_pixel_format = *fmt;
                return true;
            }
            return false;
        }

        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: {
            const char **dir = (const char **)data;
            if (dir) {
                *dir = SYSTEM_DIR_PATH;
                return true;
            }
            return false;
        }

        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: {
            const char **dir = (const char **)data;
            if (dir) {
                *dir = SAVE_DIR_PATH;
                return true;
            }
            return false;
        }

        case RETRO_ENVIRONMENT_SET_MEMORY_MAPS: {
            const struct retro_memory_map *mmap = (const struct retro_memory_map *)data;
            if (!mmap || (!mmap->descriptors && mmap->num_descriptors > 0)) {
                return false;
            }
            unsigned count = (mmap->num_descriptors > MAX_MEM_DESCS)
                                 ? MAX_MEM_DESCS
                                 : mmap->num_descriptors;
            if (count > 0) {
                memcpy(g_mem_descs, mmap->descriptors,
                       count * sizeof(struct retro_memory_descriptor));
            }
            g_num_mem_descs = count;
            return true;
        }

        case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
            return true;

        case RETRO_ENVIRONMENT_GET_VARIABLE: {
            struct retro_variable *var = (struct retro_variable *)data;
            if (!var || !var->key) {
                return false;
            }
            if (strcmp(var->key, "gpsp_drc") == 0) {
                var->value = "enabled";
                return true;
            }
            if (strcmp(var->key, "gpsp_sound_rate") == 0) {
                var->value = "32768";
                return true;
            }
            if (strcmp(var->key, "gpsp_color_correction") == 0 ||
                strcmp(var->key, "gpsp_interframe_blending") == 0) {
                var->value = "disabled";
                return true;
            }
            return false;
        }

        case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE: {
            int *val = (int *)data;
            if (val) {
                *val = g_av_enable;
                return true;
            }
            return false;
        }

        default:
            return false;
    }
}

static void present_frame_vsync(int wait_vblank) {
    void *fb_ptr = (void *)((uintptr_t)PSP_VRAM_BASE + g_fb_offsets[g_fb_idx]);
    // Queue atomic hardware flip at next VBlank (never mid-scanline)
    sceDisplaySetFrameBuf(fb_ptr, PSP_VRAM_STRIDE, PSP_DISPLAY_PIXEL_FORMAT_565,
                          PSP_DISPLAY_SETBUF_NEXTFRAME);
    if (wait_vblank) {
        sceDisplayWaitVblankStart();
    }
    g_fb_idx = (g_fb_idx + 1) % 3;
    g_draw_buffer_rel = (void *)g_fb_offsets[g_fb_idx];
}

static void gu_render_game_texture(unsigned tex_w, unsigned tex_h,
                                   const void *src_data, size_t src_pitch,
                                   int sync_after) {
    sceGuSync(0, 0);
    sceGuStart(GU_DIRECT, gu_list);
    sceGuDrawBuffer(GU_PSM_5650, (void *)g_fb_offsets[g_fb_idx], 512);

    if (src_data != NULL) {
        // Upload BGR555 framebuffer directly into fast EDRAM VRAM via GE DMA
        sceGuCopyImage(GU_PSM_5551, 0, 0, (int)tex_w, (int)tex_h,
                       (int)(src_pitch >> 1), (void *)src_data,
                       0, 0, 512, PSP_TEX_VRAM_ADDR);
        sceGuTexSync();
        sceGuTexFlush();
    }

    if (g_video_scale != 2 && (g_clear_frames > 0 || src_data == NULL)) {
        sceGuClearColor(0x00000000);
        sceGuClear(GU_COLOR_BUFFER_BIT);
        if (g_clear_frames > 0) {
            g_clear_frames--;
        }
    }

    sceGuTexMode(GU_PSM_5551, 0, 0, 0);
    sceGuTexImage(0, 512, 512, 512, PSP_TEX_VRAM_ADDR);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
    sceGuTexFilter(g_bilinear_filter ? GU_LINEAR : GU_NEAREST,
                   g_bilinear_filter ? GU_LINEAR : GU_NEAREST);

    short dst_x, dst_y, dst_w, dst_h;
    if (g_video_scale == 0) {
        // Mode 0: 1:1 Original
        dst_w = (short)tex_w;
        dst_h = (short)tex_h;
        dst_x = (short)((PSP_SCREEN_WIDTH - dst_w) / 2);
        dst_y = (short)((PSP_SCREEN_HEIGHT - dst_h) / 2);
    } else if (g_video_scale == 2) {
        // Mode 2: 16:9 Fullscreen
        dst_w = PSP_SCREEN_WIDTH;
        dst_h = PSP_SCREEN_HEIGHT;
        dst_x = 0;
        dst_y = 0;
    } else {
        // Mode 1: Native Aspect Ratio (4:3 -> 362x272 for SNES, 3:2 -> 408x272 for GBA)
        float ar = (g_core_aspect_ratio > 0.0f)
                       ? g_core_aspect_ratio
                       : ((tex_h > 0) ? ((float)tex_w / (float)tex_h) : CORE_DEFAULT_AR);
        dst_h = PSP_SCREEN_HEIGHT;
        dst_w = (short)((float)PSP_SCREEN_HEIGHT * ar);
        if (dst_w > PSP_SCREEN_WIDTH) {
            dst_w = PSP_SCREEN_WIDTH;
        }
        dst_x = (short)((PSP_SCREEN_WIDTH - dst_w) / 2);
        dst_y = 0;
    }

    struct GuVertex *vertices = (struct GuVertex *)sceGuGetMemory(2 * sizeof(struct GuVertex));
    if (vertices) {
        vertices[0].u = 0;
        vertices[0].v = 0;
        vertices[0].x = dst_x;
        vertices[0].y = dst_y;
        vertices[0].z = 0;

        vertices[1].u = (unsigned short)tex_w;
        vertices[1].v = (unsigned short)tex_h;
        vertices[1].x = (short)(dst_x + dst_w);
        vertices[1].y = (short)(dst_y + dst_h);
        vertices[1].z = 0;

        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2, 0, vertices);
    }

    sceGuFinish();
    if (sync_after) {
        sceGuSync(0, 0);
    }
}

static void video_refresh_cb(const void *data, unsigned width, unsigned height, size_t pitch) {
    // Update FPS counter over 500 ms windows (counts emulated frames, including skipped frames)
    uint32_t now_us = sceKernelGetSystemTimeLow();
    if (g_fps_last_us == 0) {
        g_fps_last_us = now_us;
    }
    g_fps_frame_count++;
    uint32_t elapsed_us = now_us - g_fps_last_us;
    if (elapsed_us >= 500000u) {
        g_current_fps = (int)(((uint64_t)g_fps_frame_count * 1000000ULL + (elapsed_us / 2)) / elapsed_us);
        g_fps_frame_count = 0;
        g_fps_last_us = now_us;
    }

    // Skip GPU upload and swap completely on frameskipped/duplicate frames
    if (data == NULL || width == 0 || height == 0) {
        return;
    }

    unsigned tex_w = (width > 512) ? 512 : width;
    unsigned tex_h = (height > 512) ? 512 : height;
    g_last_tex_w = tex_w;
    g_last_tex_h = tex_h;

    // Flush only the rendered frame range so the rest of the CPU D-cache stays hot
    uintptr_t start = (uintptr_t)data & ~(uintptr_t)63;
    uintptr_t end = ((uintptr_t)data + (size_t)tex_h * pitch + 63u) & ~(uintptr_t)63;
    sceKernelDcacheWritebackRange((const void *)start, (unsigned int)(end - start));

    const char *notif = pspra_get_active_notification();
    if (notif == NULL && g_status_toast_frames > 0 && g_status_toast[0] != '\0') {
        notif = g_status_toast;
    } else if (notif == NULL && g_sram_osd_frames > 0) {
        notif = "SRAM Saved";
    }
    static int prev_osd_mask = 0;
    int osd_mask = (g_show_fps ? 1 : 0) | (notif != NULL ? 2 : 0);
    if ((prev_osd_mask & ~osd_mask) != 0) {
        g_clear_frames = 3;
    }
    prev_osd_mask = osd_mask;
    int need_cpu_osd = (osd_mask != 0);

    // Always wait for GE completion before presenting so the back buffer is complete
    // and the core's framebuffer is no longer being read by GE DMA.
    gu_render_game_texture(tex_w, tex_h, data, pitch, 1);

    // Render OSD FPS counter, achievement banner, or status toast directly onto VRAM
    if (need_cpu_osd) {
        uint16_t *vram = (uint16_t *)((uintptr_t)PSP_VRAM_BASE + (uintptr_t)g_draw_buffer_rel);
        if (g_show_fps) {
            char fps_text[16];
            snprintf(fps_text, sizeof(fps_text), "FPS:%3d", g_current_fps);
            vram_fill_rect(vram, PSP_SCREEN_WIDTH - 66, 4, 62, 14, 0x1861);
            vram_draw_rect_border(vram, PSP_SCREEN_WIDTH - 66, 4, 62, 14, 0x06BF);
            vram_draw_text(vram, PSP_SCREEN_WIDTH - 63, 7, fps_text, 0x07FF);
        }
        if (notif != NULL) {
            osd_draw_banner(vram, notif);
        }
    }

    // Defer buffer swap to the main loop's VBlank sync point to eliminate mid-frame tearing
    g_frame_pending_swap = 1;
}

#define HOME_MENU_ITEMS        12
#define MAX_ACHIEVEMENT_LIST   256
#define ACH_VISIBLE_ROWS       7

static uint32_t read_menu_buttons(void);

static void draw_wrapped_text(uint16_t *vram, int x, int y, int max_chars,
                              int max_lines, int line_h,
                              const char *text, uint16_t color) {
    if (!text || text[0] == '\0' || max_chars <= 0 || max_lines <= 0) {
        return;
    }

    const char *p = text;
    for (int line = 0; line < max_lines && *p != '\0'; line++) {
        while (*p == ' ') {
            p++;
        }
        if (*p == '\0') {
            break;
        }

        int len = (int)strlen(p);
        int take = (len <= max_chars) ? len : max_chars;
        if (len > max_chars) {
            int split = -1;
            for (int k = max_chars; k > 0; k--) {
                if (p[k] == ' ') {
                    split = k;
                    break;
                }
            }
            if (split > 0) {
                take = split;
            }
        }

        char line_buf[64];
        if (take >= (int)sizeof(line_buf)) {
            take = (int)sizeof(line_buf) - 1;
        }
        memcpy(line_buf, p, (size_t)take);
        line_buf[take] = '\0';
        vram_draw_text(vram, x, y + line * line_h, line_buf, color);
        p += take;
    }
}

static void draw_achievements_screen(uint16_t *vram,
                                     const pspra_achievement_info_t *list,
                                     int count, int unlocked_count,
                                     int earned_points, int total_points,
                                     int selected, int scroll_offset,
                                     int alloc_failed) {
    const uint16_t panel_bg     = 0x1861; // Dark navy-slate (BGR565)
    const uint16_t header_bg    = 0x28A3; // Header bar
    const uint16_t footer_bg    = 0x1041; // Darker description box
    const uint16_t border_color = 0x06BF; // Gold accent
    const uint16_t div_color    = 0x39E7; // Subtle divider
    const uint16_t sel_bg       = 0x4186; // Highlighted row background
    const uint16_t title_color  = 0x07FF; // Bright yellow/gold
    const uint16_t text_normal  = 0xFFFF; // White
    const uint16_t text_hint    = 0xBDF7; // Light grey
    const uint16_t color_green  = 0x07E0; // Unlocked highlight
    const uint16_t color_dim    = 0x8410; // Locked dimmed grey
    const uint16_t color_hc     = 0x319F; // Coral red [HARDCORE]
    const uint16_t color_sc     = 0xFE8C; // Cyan [SOFTCORE]

    const int box_x = 8;
    const int box_y = 6;
    const int box_w = 464;
    const int box_h = 260;

    vram_dim_screen(vram);

    vram_fill_rect(vram, box_x, box_y, box_w, box_h, panel_bg);
    vram_fill_rect(vram, box_x, box_y, box_w, 34, header_bg);
    vram_fill_rect(vram, box_x, box_y + 34, box_w, 1, border_color);
    vram_draw_rect_border(vram, box_x, box_y, box_w, box_h, border_color);

    const int is_hardcore =
        (pspra_config_get()->hardcore_mode || pspra_is_hardcore_enabled()) ? 1 : 0;
    const char *hc_badge = is_hardcore ? "[HARDCORE]" : "[SOFTCORE]";
    uint16_t hc_color = is_hardcore ? color_hc : color_sc;

    const char *raw_title = pspra_get_game_title();
    char hdr_title[44];
    snprintf(hdr_title, sizeof(hdr_title), "%s",
             (raw_title && raw_title[0] != '\0') ? raw_title : "RetroAchievements");
    if ((int)strlen(hdr_title) > 42) {
        hdr_title[39] = '.';
        hdr_title[40] = '.';
        hdr_title[41] = '.';
        hdr_title[42] = '\0';
    }
    vram_draw_text(vram, box_x + 10, box_y + 6, hdr_title, title_color);
    vram_draw_text(vram, box_x + box_w - 10 - (int)strlen(hc_badge) * 8,
                   box_y + 6, hc_badge, hc_color);

    char prog_buf[64];
    if (count > 0) {
        snprintf(prog_buf, sizeof(prog_buf),
                 "Unlocked: %d/%d | Points: %d/%d",
                 unlocked_count, count, earned_points, total_points);
    } else {
        snprintf(prog_buf, sizeof(prog_buf), "Status: Offline or Unsupported ROM");
    }
    vram_draw_text(vram, box_x + 10, box_y + 20, prog_buf, text_hint);

    if (count > 0) {
        char idx_buf[20];
        snprintf(idx_buf, sizeof(idx_buf), "%d/%d", selected + 1, count);
        vram_draw_text(vram, box_x + box_w - 10 - (int)strlen(idx_buf) * 8,
                       box_y + 20, idx_buf, text_normal);
    }

    if (alloc_failed) {
        const char *err = "Out of memory loading achievements";
        vram_draw_text(vram, box_x + (box_w - (int)strlen(err) * 8) / 2,
                       box_y + 116, err, color_hc);
    } else if (count <= 0) {
        const char *msg = "No achievements loaded (Offline or Unsupported ROM)";
        vram_draw_text(vram, box_x + (box_w - (int)strlen(msg) * 8) / 2,
                       box_y + 116, msg, text_hint);
    } else {
        for (int row = 0; row < ACH_VISIBLE_ROWS; row++) {
            int idx = scroll_offset + row;
            if (idx >= count) {
                break;
            }
            const pspra_achievement_info_t *ach = &list[idx];
            int row_y = box_y + 42 + row * 18;
            int is_sel = (idx == selected);

            if (is_sel) {
                vram_fill_rect(vram, box_x + 6, row_y - 2, box_w - 12, 15, sel_bg);
                vram_draw_rect_border(vram, box_x + 6, row_y - 2, box_w - 12, 15, border_color);
            }

            const char *tag = ach->unlocked ? "[UNLOCKED]" : "[LOCKED]  ";
            uint16_t tag_color = ach->unlocked ? color_green : (is_sel ? text_hint : color_dim);
            vram_draw_text(vram, box_x + 10, row_y + 2, tag, tag_color);

            char suffix[32];
            if (ach->is_missable) {
                snprintf(suffix, sizeof(suffix), " (%u pts) [MISSABLE]", ach->points);
            } else {
                snprintf(suffix, sizeof(suffix), " (%u pts)", ach->points);
            }

            int max_title = 44 - (int)strlen(suffix);
            if (max_title < 4) {
                max_title = 4;
            }

            char trunc_title[48];
            if ((int)strlen(ach->title) > max_title) {
                int copy_len = max_title - 3;
                if (copy_len < 1) copy_len = 1;
                memcpy(trunc_title, ach->title, (size_t)copy_len);
                memcpy(trunc_title + copy_len, "...", 4);
            } else {
                snprintf(trunc_title, sizeof(trunc_title), "%s", ach->title);
            }

            char row_buf[64];
            snprintf(row_buf, sizeof(row_buf), "%s%s", trunc_title, suffix);
            uint16_t row_color = is_sel ? title_color : (ach->unlocked ? text_normal : text_hint);
            vram_draw_text(vram, box_x + 98, row_y + 2, row_buf, row_color);
        }

        // Footer description box for the currently selected achievement
        const pspra_achievement_info_t *sel_ach = &list[selected];
        const int fbox_x = box_x + 6;
        const int fbox_y = box_y + 170;
        const int fbox_w = box_w - 12;
        const int fbox_h = 66;
        vram_fill_rect(vram, fbox_x, fbox_y, fbox_w, fbox_h, footer_bg);
        vram_draw_rect_border(vram, fbox_x, fbox_y, fbox_w, fbox_h, div_color);

        char full_hdr[56];
        if (sel_ach->is_missable) {
            snprintf(full_hdr, sizeof(full_hdr), "%s (%u pts) [MISSABLE]",
                     sel_ach->title, sel_ach->points);
        } else {
            snprintf(full_hdr, sizeof(full_hdr), "%s (%u pts)",
                     sel_ach->title, sel_ach->points);
        }
        vram_draw_text(vram, fbox_x + 6, fbox_y + 4, full_hdr, title_color);
        draw_wrapped_text(vram, fbox_x + 6, fbox_y + 16, 54, 4, 12,
                          sel_ach->description, text_normal);
    }

    const char *hints = "[UP/DOWN] Nav  [L/R] Page +/-5  [O/TRIANGLE] Back";
    vram_draw_text(vram, box_x + (box_w - (int)strlen(hints) * 8) / 2,
                   box_y + 244, hints, text_hint);
}

static uint32_t run_achievements_screen(void) {
    pspra_achievement_info_t *list = (pspra_achievement_info_t *)malloc(
        MAX_ACHIEVEMENT_LIST * sizeof(pspra_achievement_info_t));
    int count = 0;
    int unlocked_count = 0;
    int total_points = 0;
    int earned_points = 0;
    int alloc_failed = (list == NULL) ? 1 : 0;

    if (list) {
        count = pspra_get_achievements(list, MAX_ACHIEVEMENT_LIST,
                                       &unlocked_count, &total_points, &earned_points);
    }

    int selected = 0;
    int scroll_offset = 0;
    int open = 1;
    uint32_t prev_btns = read_menu_buttons();

    while (g_running && open) {
        uint32_t btns = read_menu_buttons();
        uint32_t pressed = btns & ~prev_btns;
        prev_btns = btns;

        if (count > 0) {
            if (pressed & PSP_CTRL_UP) {
                selected = (selected + count - 1) % count;
            }
            if (pressed & PSP_CTRL_DOWN) {
                selected = (selected + 1) % count;
            }
            if (pressed & PSP_CTRL_LTRIGGER) {
                selected -= 5;
                if (selected < 0) {
                    selected = 0;
                }
            }
            if (pressed & PSP_CTRL_RTRIGGER) {
                selected += 5;
                if (selected >= count) {
                    selected = count - 1;
                }
            }

            if (selected < scroll_offset) {
                scroll_offset = selected;
            } else if (selected >= scroll_offset + ACH_VISIBLE_ROWS) {
                scroll_offset = selected - ACH_VISIBLE_ROWS + 1;
            }
        }

        if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE | PSP_CTRL_HOME)) {
            open = 0;
        }

        gu_render_game_texture(g_last_tex_w, g_last_tex_h, NULL, 0, 1);
        uint16_t *vram = (uint16_t *)((uintptr_t)PSP_VRAM_BASE + (uintptr_t)g_draw_buffer_rel);
        draw_achievements_screen(vram, list, count, unlocked_count,
                                 earned_points, total_points,
                                 selected, scroll_offset, alloc_failed);

        present_frame_vsync(1);
    }

    if (list) {
        free(list);
    }
    return prev_btns;
}

static void draw_home_menu(uint16_t *vram, int selected) {
    const uint16_t panel_bg     = 0x1861; // Dark navy-slate in BGR565
    const uint16_t header_bg    = 0x28A3; // Slightly lighter header bar
    const uint16_t border_color = 0x06BF; // Gold accent
    const uint16_t div_color    = 0x39E7; // Subtle divider
    const uint16_t sel_bg       = 0x4186; // Highlighted row background
    const uint16_t title_color  = 0x07FF; // Bright yellow/gold
    const uint16_t text_normal  = 0xFFFF; // White
    const uint16_t text_hint    = 0xBDF7; // Light grey
    const uint16_t text_locked  = 0x8410; // Dimmed grey for locked item
    const uint16_t text_warn    = 0x319F; // Coral red warning
    const uint16_t text_ok      = 0x07E0; // Green confirmation

    const int box_x = 40;
    const int box_y = 8;
    const int box_w = 400;
    const int box_h = 256;

    // Dim the live game frame behind the menu so video changes are visible in real time
    vram_dim_screen(vram);

    vram_fill_rect(vram, box_x, box_y, box_w, box_h, panel_bg);
    vram_fill_rect(vram, box_x, box_y, box_w, 20, header_bg);
    vram_fill_rect(vram, box_x, box_y + 20, box_w, 1, border_color);
    vram_draw_rect_border(vram, box_x, box_y, box_w, box_h, border_color);

    const char *title = active_core_menu_title();
    int title_x = box_x + (box_w - (int)strlen(title) * 8) / 2;
    vram_draw_text(vram, title_x, box_y + 6, title, title_color);

    char scale_1x1_buf[24];
    const char *scale_label = active_core_aspect_label();
    if (g_video_scale == 0) {
        snprintf(scale_1x1_buf, sizeof(scale_1x1_buf), "1:1 (%ux%u)",
                 (unsigned)g_last_tex_w, (unsigned)g_last_tex_h);
        scale_label = scale_1x1_buf;
    } else if (g_video_scale == 2) {
        scale_label = "Fullscreen";
    }
    const char *filter_label = g_bilinear_filter ? "Bilinear" : "Nearest";
    const char *fps_label = g_show_fps ? "On" : "Off";
    const int is_hardcore =
        (pspra_config_get()->hardcore_mode || pspra_is_hardcore_enabled()) ? 1 : 0;

    char items[HOME_MENU_ITEMS][48];
    snprintf(items[0], sizeof(items[0]), "Resume Game");
    snprintf(items[1], sizeof(items[1]), "State Slot:   < %d >", g_state_slot);
    snprintf(items[2], sizeof(items[2]), "Save State (Slot %d)", g_state_slot);
    if (is_hardcore) {
        snprintf(items[3], sizeof(items[3]), "Load State [Locked - Hardcore]");
    } else {
        snprintf(items[3], sizeof(items[3]), "Load State (Slot %d)", g_state_slot);
    }
    snprintf(items[4], sizeof(items[4]), "Achievements");
    snprintf(items[5], sizeof(items[5]), "Resolution:   < %s >", scale_label);
    snprintf(items[6], sizeof(items[6]), "Video Filter: < %s >", filter_label);
    snprintf(items[7], sizeof(items[7]), "FPS Counter:  < %s >", fps_label);
    snprintf(items[8], sizeof(items[8]), "Controls / Remap Buttons");
    snprintf(items[9], sizeof(items[9]), "Save Settings");
    snprintf(items[10], sizeof(items[10]), "Close Content / Load ROM");
    snprintf(items[11], sizeof(items[11]), "Exit to XMB");

    for (int i = 0; i < HOME_MENU_ITEMS; i++) {
        int row_y = box_y + 24 + i * 15;
        uint16_t row_color = (i == 3 && is_hardcore) ? text_locked : text_normal;
        if (i == selected) {
            vram_fill_rect(vram, box_x + 8, row_y - 2, box_w - 16, 12, sel_bg);
            vram_draw_rect_border(vram, box_x + 8, row_y - 2, box_w - 16, 12, border_color);
            vram_draw_text(vram, box_x + 14, row_y, ">", title_color);
            vram_draw_text(vram, box_x + 28, row_y, items[i],
                           (i == 3 && is_hardcore) ? text_warn : title_color);
        } else {
            vram_draw_text(vram, box_x + 28, row_y, items[i], row_color);
        }
    }

    vram_fill_rect(vram, box_x + 12, box_y + 202, box_w - 24, 1, div_color);
    if (g_menu_status_msg[0] != '\0') {
        uint16_t status_color = g_menu_status_is_error ? text_warn : text_ok;
        int sx = box_x + (box_w - (int)strlen(g_menu_status_msg) * 8) / 2;
        if (sx < box_x + 8) sx = box_x + 8;
        vram_draw_text(vram, sx, box_y + 208, g_menu_status_msg, status_color);
    }

    const char *hint1 = "[UP/DN] Select  [L/R] Change  [X/O] Confirm";
    const char *hint2 = "[HOME / TRIANGLE] Resume Game";
    vram_draw_text(vram, box_x + (box_w - (int)strlen(hint1) * 8) / 2, box_y + 222, hint1, text_hint);
    vram_draw_text(vram, box_x + (box_w - (int)strlen(hint2) * 8) / 2, box_y + 236, hint2, text_hint);
}

static uint32_t read_menu_buttons(void) {
    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    sceCtrlReadBufferPositive(&pad, 1);

    uint32_t btns = pad.Buttons | (read_buttons_with_home() & PSP_CTRL_HOME);
    if (pad.Ly < 64)  btns |= PSP_CTRL_UP;
    if (pad.Ly > 192) btns |= PSP_CTRL_DOWN;
    if (pad.Lx < 64)  btns |= PSP_CTRL_LEFT;
    if (pad.Lx > 192) btns |= PSP_CTRL_RIGHT;
    return btns;
}

static uint32_t psp_btn_id_to_mask(int btn_id) {
    switch (btn_id) {
        case PSPRA_BTN_CROSS:    return PSP_CTRL_CROSS;
        case PSPRA_BTN_CIRCLE:   return PSP_CTRL_CIRCLE;
        case PSPRA_BTN_SQUARE:   return PSP_CTRL_SQUARE;
        case PSPRA_BTN_TRIANGLE: return PSP_CTRL_TRIANGLE;
        case PSPRA_BTN_L:        return PSP_CTRL_LTRIGGER;
        case PSPRA_BTN_R:        return PSP_CTRL_RTRIGGER;
        case PSPRA_BTN_START:    return PSP_CTRL_START;
        case PSPRA_BTN_SELECT:   return PSP_CTRL_SELECT;
        default:                 return PSP_CTRL_CROSS;
    }
}

static const char *psp_btn_id_to_label(int btn_id) {
    switch (btn_id) {
        case PSPRA_BTN_CROSS:    return "Cross (X)";
        case PSPRA_BTN_CIRCLE:   return "Circle (O)";
        case PSPRA_BTN_SQUARE:   return "Square";
        case PSPRA_BTN_TRIANGLE: return "Triangle";
        case PSPRA_BTN_L:        return "L Trigger";
        case PSPRA_BTN_R:        return "R Trigger";
        case PSPRA_BTN_START:    return "START";
        case PSPRA_BTN_SELECT:   return "SELECT";
        default:                 return "Unknown";
    }
}

static int psp_mask_to_btn_id(uint32_t pressed) {
    if (pressed & PSP_CTRL_CROSS)    return PSPRA_BTN_CROSS;
    if (pressed & PSP_CTRL_CIRCLE)   return PSPRA_BTN_CIRCLE;
    if (pressed & PSP_CTRL_SQUARE)   return PSPRA_BTN_SQUARE;
    if (pressed & PSP_CTRL_TRIANGLE) return PSPRA_BTN_TRIANGLE;
    if (pressed & PSP_CTRL_LTRIGGER) return PSPRA_BTN_L;
    if (pressed & PSP_CTRL_RTRIGGER) return PSPRA_BTN_R;
    if (pressed & PSP_CTRL_START)    return PSPRA_BTN_START;
    if (pressed & PSP_CTRL_SELECT)   return PSPRA_BTN_SELECT;
    return -1;
}

typedef struct {
    int map_idx;
    const char *label;
} RemapEntry;

static int get_active_remap_entries(RemapEntry *out_entries) {
    int n = 0;
    out_entries[n++] = (RemapEntry){ PSPRA_MAP_B,      "Button B" };
    out_entries[n++] = (RemapEntry){ PSPRA_MAP_A,      "Button A" };
    if (g_active_core != CORE_KIND_GBA) {
        out_entries[n++] = (RemapEntry){ PSPRA_MAP_Y,  "Button Y" };
        out_entries[n++] = (RemapEntry){ PSPRA_MAP_X,  "Button X" };
    }
    out_entries[n++] = (RemapEntry){ PSPRA_MAP_L,      "L Shoulder" };
    out_entries[n++] = (RemapEntry){ PSPRA_MAP_R,      "R Shoulder" };
    out_entries[n++] = (RemapEntry){ PSPRA_MAP_START,  "START" };
    out_entries[n++] = (RemapEntry){ PSPRA_MAP_SELECT, "SELECT" };
    return n;
}

static void draw_controls_remap_screen(uint16_t *vram, const RemapEntry *entries, int num_entries,
                                       int selected, int waiting_for_key, const char *notice) {
    const uint16_t panel_bg     = 0x1861; // Dark navy-slate in BGR565 (matches Home Menu)
    const uint16_t header_bg    = 0x28A3; // Slightly lighter header bar
    const uint16_t border_color = 0x06BF; // Gold accent
    const uint16_t div_color    = 0x39E7; // Subtle divider
    const uint16_t sel_bg       = 0x4186; // Highlighted row background
    const uint16_t wait_bg      = 0x218A; // Active key-capture highlight
    const uint16_t title_color  = 0x07FF; // Bright yellow/gold
    const uint16_t text_normal  = 0xFFFF; // White
    const uint16_t text_hint    = 0xBDF7; // Light grey
    const uint16_t text_ok      = 0x07E0; // Green confirmation
    const uint16_t text_wait    = 0x07FF; // Bright yellow/gold while listening

    const int box_x = 40;
    const int box_y = 8;
    const int box_w = 400;
    const int box_h = 256;

    vram_dim_screen(vram);
    vram_fill_rect(vram, box_x, box_y, box_w, box_h, panel_bg);
    vram_fill_rect(vram, box_x, box_y, box_w, 20, header_bg);
    vram_fill_rect(vram, box_x, box_y + 20, box_w, 1, border_color);
    vram_draw_rect_border(vram, box_x, box_y, box_w, box_h, border_color);

    const char *title = (g_active_core == CORE_KIND_GBA)
                            ? "GBA CONTROLS - REMAP BUTTONS"
                            : "SNES CONTROLS - REMAP BUTTONS";
    vram_draw_text(vram, box_x + (box_w - (int)strlen(title) * 8) / 2, box_y + 6, title, title_color);

    const pspra_config_t *cfg = pspra_config_get();
    const int total_rows = num_entries + 2; // + Reset to Defaults + Back

    for (int i = 0; i < total_rows; i++) {
        int row_y = box_y + 26 + i * 17;
        char line[56];

        if (i < num_entries) {
            int map_idx = entries[i].map_idx;
            if (waiting_for_key && i == selected) {
                snprintf(line, sizeof(line), "%-14s [Press a PSP button...]", entries[i].label);
            } else {
                snprintf(line, sizeof(line), "%-14s [%s]",
                         entries[i].label, psp_btn_id_to_label(cfg->button_map[map_idx]));
            }
        } else if (i == num_entries) {
            snprintf(line, sizeof(line), "Reset to Defaults");
        } else {
            snprintf(line, sizeof(line), "Back to Pause Menu");
        }

        if (i == selected) {
            uint16_t bg = (waiting_for_key && i < num_entries) ? wait_bg : sel_bg;
            uint16_t fg = (waiting_for_key && i < num_entries) ? text_wait : title_color;
            vram_fill_rect(vram, box_x + 8, row_y - 2, box_w - 16, 13, bg);
            vram_draw_rect_border(vram, box_x + 8, row_y - 2, box_w - 16, 13, border_color);
            vram_draw_text(vram, box_x + 14, row_y + 1, ">", fg);
            vram_draw_text(vram, box_x + 28, row_y + 1, line, fg);
        } else {
            vram_draw_text(vram, box_x + 28, row_y + 1, line, text_normal);
        }
    }

    vram_fill_rect(vram, box_x + 12, box_y + 201, box_w - 24, 1, div_color);
    if (notice && notice[0] != '\0') {
        int nx = box_x + (box_w - (int)strlen(notice) * 8) / 2;
        if (nx < box_x + 8) nx = box_x + 8;
        vram_draw_text(vram, nx, box_y + 207, notice, text_ok);
    }

    const char *hint1 = waiting_for_key
                            ? "Press: X / O / Square / Triangle / L / R / START / SELECT"
                            : "[UP/DOWN] Select Button   [X] Remap   [O] Back";
    const char *hint2 = waiting_for_key
                            ? "[HOME] Cancel remapping"
                            : "D-Pad & Analog Stick always control directions";
    vram_draw_text(vram, box_x + (box_w - (int)strlen(hint1) * 8) / 2, box_y + 223, hint1, text_hint);
    vram_draw_text(vram, box_x + (box_w - (int)strlen(hint2) * 8) / 2, box_y + 237, hint2, text_hint);
}

static uint32_t run_controls_remap_screen(void) {
    RemapEntry entries[PSPRA_MAP_COUNT];
    int num_entries = get_active_remap_entries(entries);
    int total_rows = num_entries + 2;
    int selected = 0;
    int waiting_for_key = 0;
    char notice[64] = "";

    uint32_t prev_btns = read_menu_buttons();

    while (g_running) {
        if (g_system_suspending) {
            save_sram_to_disk(g_sram_path);
            while (g_running && g_system_suspending) {
                sceKernelDelayThread(50 * 1000);
            }
            continue;
        }
        handle_system_resume_and_wifi();

        uint32_t btns = read_menu_buttons();
        uint32_t pressed = btns & ~prev_btns;
        prev_btns = btns;

        if (waiting_for_key) {
            if (pressed & PSP_CTRL_HOME) {
                waiting_for_key = 0;
                snprintf(notice, sizeof(notice), "Remapping cancelled");
            } else {
                int new_btn = psp_mask_to_btn_id(pressed);
                if (new_btn >= 0) {
                    int target_map = entries[selected].map_idx;
                    const pspra_config_t *cfg = pspra_config_get();
                    int old_btn = cfg->button_map[target_map];

                    /* Swap if another visible core button already uses new_btn */
                    for (int i = 0; i < num_entries; i++) {
                        int other_map = entries[i].map_idx;
                        if (other_map != target_map && cfg->button_map[other_map] == new_btn) {
                            pspra_config_set_button_map(other_map, old_btn);
                            break;
                        }
                    }
                    pspra_config_set_button_map(target_map, new_btn);
                    pspra_config_save("config.ini", NULL);

                    snprintf(notice, sizeof(notice), "%s -> %s (saved)",
                             entries[selected].label, psp_btn_id_to_label(new_btn));
                    waiting_for_key = 0;
                }
            }
        } else {
            if (pressed & PSP_CTRL_UP) {
                selected = (selected + total_rows - 1) % total_rows;
            }
            if (pressed & PSP_CTRL_DOWN) {
                selected = (selected + 1) % total_rows;
            }
            if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_HOME)) {
                break;
            }
            if (pressed & PSP_CTRL_CROSS) {
                if (selected < num_entries) {
                    waiting_for_key = 1;
                    notice[0] = '\0';
                    /* Wait for Cross release so it is not immediately captured */
                    while (g_running && (read_menu_buttons() & PSP_CTRL_CROSS) != 0) {
                        gu_render_game_texture(g_last_tex_w, g_last_tex_h, NULL, 0, 1);
                        uint16_t *vram = (uint16_t *)((uintptr_t)PSP_VRAM_BASE + (uintptr_t)g_draw_buffer_rel);
                        draw_controls_remap_screen(vram, entries, num_entries, selected, 1, notice);
                        present_frame_vsync(1);
                    }
                    prev_btns = read_menu_buttons();
                    continue;
                } else if (selected == num_entries) {
                    pspra_config_reset_button_map();
                    pspra_config_save("config.ini", NULL);
                    snprintf(notice, sizeof(notice), "Controls reset to defaults (saved)");
                } else {
                    break;
                }
            }
        }

        gu_render_game_texture(g_last_tex_w, g_last_tex_h, NULL, 0, 1);
        uint16_t *vram = (uint16_t *)((uintptr_t)PSP_VRAM_BASE + (uintptr_t)g_draw_buffer_rel);
        draw_controls_remap_screen(vram, entries, num_entries, selected, waiting_for_key, notice);
        present_frame_vsync(1);
    }

    return read_menu_buttons();
}

static void adjust_home_menu_option(int selected, int delta, int *video_dirty) {
    if (selected == 1) {
        g_state_slot = (g_state_slot + 10 + delta) % 10;
    } else if (selected == 5) {
        g_video_scale = (g_video_scale + 3 + delta) % 3;
        g_clear_frames = 3;
        if (video_dirty) *video_dirty = 1;
    } else if (selected == 6) {
        g_bilinear_filter = !g_bilinear_filter;
        if (video_dirty) *video_dirty = 1;
    } else if (selected == 7) {
        g_show_fps = !g_show_fps;
        if (video_dirty) *video_dirty = 1;
    }
}

static void run_home_menu(void) {
    int selected = 0;
    int menu_open = 1;
    int video_dirty = 0;
    uint32_t prev_btns = read_menu_buttons() | PSP_CTRL_HOME;
    g_menu_status_msg[0] = '\0';
    g_menu_status_is_error = 0;

    while (g_running && menu_open) {
        if (g_system_suspending) {
            save_sram_to_disk(g_sram_path);
            while (g_running && g_system_suspending) {
                sceKernelDelayThread(50 * 1000);
            }
            continue;
        }
        handle_system_resume_and_wifi();

        uint32_t btns = read_menu_buttons();
        uint32_t pressed = btns & ~prev_btns;
        prev_btns = btns;

        if (pressed & PSP_CTRL_UP) {
            selected = (selected + HOME_MENU_ITEMS - 1) % HOME_MENU_ITEMS;
        }
        if (pressed & PSP_CTRL_DOWN) {
            selected = (selected + 1) % HOME_MENU_ITEMS;
        }
        if (pressed & PSP_CTRL_LEFT) {
            adjust_home_menu_option(selected, -1, &video_dirty);
        }
        if (pressed & PSP_CTRL_RIGHT) {
            adjust_home_menu_option(selected, 1, &video_dirty);
        }
        if (pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE)) {
            if (selected == 0) {
                menu_open = 0;
            } else if (selected == 2) {
                save_state_slot(g_state_slot);
            } else if (selected == 3) {
                if (load_state_slot(g_state_slot)) {
                    menu_open = 0;
                }
            } else if (selected == 4) {
                prev_btns = run_achievements_screen();
                continue;
            } else if (selected == 8) {
                prev_btns = run_controls_remap_screen();
                continue;
            } else if (selected == 9) {
                pspra_config_set_video(g_video_scale, g_bilinear_filter, g_show_fps);
                pspra_config_set_button_layout(g_button_layout);
                if (pspra_config_save("config.ini", NULL)) {
                    video_dirty = 0;
                    set_status_toast("Settings saved to config.ini", 0);
                } else {
                    set_status_toast("Failed to save config.ini", 1);
                }
            } else if (selected == 10) {
                g_close_content_requested = 1;
                menu_open = 0;
            } else if (selected == 11) {
                save_sram_to_disk(g_sram_path);
                g_running = 0;
                menu_open = 0;
            } else {
                adjust_home_menu_option(selected, 1, &video_dirty);
            }
        }
        if (pressed & (PSP_CTRL_HOME | PSP_CTRL_TRIANGLE)) {
            menu_open = 0;
        }

        // Re-render game frame behind the menu so resolution/filter changes show immediately
        gu_render_game_texture(g_last_tex_w, g_last_tex_h, NULL, 0, 1);
        uint16_t *vram = (uint16_t *)((uintptr_t)PSP_VRAM_BASE + (uintptr_t)g_draw_buffer_rel);
        draw_home_menu(vram, selected);

        present_frame_vsync(1);
    }

    if (video_dirty) {
        pspra_config_set_video(g_video_scale, g_bilinear_filter, g_show_fps);
        pspra_config_save("config.ini", NULL);
    }

    // Wait for menu action buttons to be released so they don't leak into gameplay
    if (g_running) {
        const uint32_t release_mask =
            PSP_CTRL_CROSS | PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE | PSP_CTRL_HOME;
        while (g_running && (read_menu_buttons() & release_mask) != 0) {
            sceDisplayWaitVblankStart();
        }
        g_joypad_mask = 0;
    }
    g_clear_frames = 3;
    g_fps_frame_count = 0;
    g_fps_last_us = sceKernelGetSystemTimeLow();
}

static void audio_sample_cb(int16_t left, int16_t right) {
    (void)left;
    (void)right;
}

static size_t audio_sample_batch_cb(const int16_t *data, size_t frames) {
#if defined(CORE_GPSP) || defined(CORE_UNIFIED)
    if (g_active_core == CORE_KIND_GBA) {
        const int out_samples = 704;
        if (g_audio_ch >= 0 && data != NULL && frames > 0) {
            uint32_t step = (uint32_t)(((uint64_t)g_core_sample_rate << 16) / PSP_AUDIO_RATE);
            uint32_t pos = g_audio_resample_phase;
            uint32_t limit = (uint32_t)frames << 16;

            while (pos < limit) {
                uint32_t idx = pos >> 16;
                uint32_t frac = pos & 0xFFFFu;
                uint32_t idx_next = (idx + 1 < frames) ? (idx + 1) : idx;

                int32_t l0 = data[idx * 2];
                int32_t r0 = data[idx * 2 + 1];
                int32_t l1 = data[idx_next * 2];
                int32_t r1 = data[idx_next * 2 + 1];

                int16_t out_l = (int16_t)(l0 + (((l1 - l0) * (int32_t)frac) >> 16));
                int16_t out_r = (int16_t)(r0 + (((r1 - r0) * (int32_t)frac) >> 16));

                uint32_t w = g_audio_ring_write;
                uint32_t r = g_audio_ring_read;
                if ((w - r) < AUDIO_RING_FRAMES) {
                    uint32_t slot = w & (AUDIO_RING_FRAMES - 1);
                    g_audio_ring[slot * 2] = out_l;
                    g_audio_ring[slot * 2 + 1] = out_r;
                    g_audio_ring_write = w + 1;
                }
                pos += step;
            }
            g_audio_resample_phase = pos - limit;

            // Keep latency bounded if audio accumulates above ~3 frames
            uint32_t buffered = g_audio_ring_write - g_audio_ring_read;
            if (buffered > (uint32_t)(out_samples * 3)) {
                g_audio_ring_read = g_audio_ring_write - (uint32_t)(out_samples * 2);
                buffered = (uint32_t)(out_samples * 2);
            }

            if (buffered >= (uint32_t)out_samples && sceAudioGetChannelRestLen(g_audio_ch) == 0) {
                int16_t *dst = g_audio_buf[g_audio_buf_idx];
                uint32_t r = g_audio_ring_read;
                for (int i = 0; i < out_samples; i++) {
                    uint32_t slot = (r + (uint32_t)i) & (AUDIO_RING_FRAMES - 1);
                    dst[i * 2] = g_audio_ring[slot * 2];
                    dst[i * 2 + 1] = g_audio_ring[slot * 2 + 1];
                }
                g_audio_ring_read = r + (uint32_t)out_samples;
                sceAudioOutput(g_audio_ch, PSP_AUDIO_VOLUME_MAX, dst);
                g_audio_buf_idx ^= 1;
            }
        }
        return frames;
    }
#endif
    if (g_audio_ch >= 0 && data != NULL && frames >= 512) {
        // Non-blocking check: only submit when the hardware channel is ready
        if (sceAudioGetChannelRestLen(g_audio_ch) == 0) {
            memcpy(g_audio_buf[g_audio_buf_idx], data, 512 * 2 * sizeof(int16_t));
            sceAudioOutput(g_audio_ch, PSP_AUDIO_VOLUME_MAX, g_audio_buf[g_audio_buf_idx]);
            g_audio_buf_idx ^= 1;
        }
    }
    return frames;
}

static void input_poll_cb(void) {
    // Non-blocking peek avoids stalling until hardware VBlank when a frame slightly exceeds 16.67 ms
    sceCtrlPeekBufferPositive(&g_pad, 1);

    uint32_t btns = g_pad.Buttons;
    const pspra_config_t *cfg = pspra_config_get();
    int16_t mask = 0;

    if (btns & psp_btn_id_to_mask(cfg->button_map[PSPRA_MAP_B]))      mask |= (1 << RETRO_DEVICE_ID_JOYPAD_B);
    if (btns & psp_btn_id_to_mask(cfg->button_map[PSPRA_MAP_A]))      mask |= (1 << RETRO_DEVICE_ID_JOYPAD_A);
    if (btns & psp_btn_id_to_mask(cfg->button_map[PSPRA_MAP_Y]))      mask |= (1 << RETRO_DEVICE_ID_JOYPAD_Y);
    if (btns & psp_btn_id_to_mask(cfg->button_map[PSPRA_MAP_X]))      mask |= (1 << RETRO_DEVICE_ID_JOYPAD_X);
    if (btns & psp_btn_id_to_mask(cfg->button_map[PSPRA_MAP_L]))      mask |= (1 << RETRO_DEVICE_ID_JOYPAD_L);
    if (btns & psp_btn_id_to_mask(cfg->button_map[PSPRA_MAP_R]))      mask |= (1 << RETRO_DEVICE_ID_JOYPAD_R);
    if (btns & psp_btn_id_to_mask(cfg->button_map[PSPRA_MAP_START]))  mask |= (1 << RETRO_DEVICE_ID_JOYPAD_START);
    if (btns & psp_btn_id_to_mask(cfg->button_map[PSPRA_MAP_SELECT])) mask |= (1 << RETRO_DEVICE_ID_JOYPAD_SELECT);

    if ((btns & PSP_CTRL_UP)    || g_pad.Ly < 64)  mask |= (1 << RETRO_DEVICE_ID_JOYPAD_UP);
    if ((btns & PSP_CTRL_DOWN)  || g_pad.Ly > 192) mask |= (1 << RETRO_DEVICE_ID_JOYPAD_DOWN);
    if ((btns & PSP_CTRL_LEFT)  || g_pad.Lx < 64)  mask |= (1 << RETRO_DEVICE_ID_JOYPAD_LEFT);
    if ((btns & PSP_CTRL_RIGHT) || g_pad.Lx > 192) mask |= (1 << RETRO_DEVICE_ID_JOYPAD_RIGHT);

    g_joypad_mask = mask;
}

static int16_t input_state_cb(unsigned port, unsigned device, unsigned index, unsigned id) {
    (void)index;
    if (port != 0 || device != RETRO_DEVICE_JOYPAD) {
        return 0;
    }
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
        return g_joypad_mask;
    }
    if (id < 16) {
        return (g_joypad_mask & (1 << id)) ? 1 : 0;
    }
    return 0;
}

// ============================================================================
// 4. DYNAMIC PRX CORE LOADER (UNIFIED MULTI-SYSTEM MODE)
// ============================================================================
#if defined(CORE_UNIFIED)
static int host_open_fn(const char *pathname, int flags, mode_t mode) {
    return open(pathname, flags, mode);
}

static int host_stat_fn(const char *pathname, struct stat *statbuf) {
    return stat(pathname, statbuf);
}

static int host_mkdir_fn(const char *pathname, mode_t mode) {
    return mkdir(pathname, mode);
}

static const pspra_core_host_t g_core_host = {
    malloc,
    calloc,
    realloc,
    free,
    strdup,
    abort,
    fopen,
    fclose,
    fread,
    fwrite,
    fseek,
    ftell,
    fseeko,
    ftello,
    fflush,
    host_open_fn,
    read,
    write,
    close,
    lseek,
    host_stat_fn,
    remove,
    rename,
    host_mkdir_fn,
    opendir,
    readdir,
    closedir,
    vprintf,
    vsnprintf,
    vsprintf,
    vsscanf,
    time,
    localtime,
    strftime,
    mbstowcs,
    wcstombs,
    rand,
    srand,
    atoi,
    strtol,
    strtoul
};

static int load_core_prx(enum CoreKind kind) {
    extern char _gp[];
    const char *prx_path = (kind == CORE_KIND_GBA)
                               ? "cores/gpsp.prx"
                               : "cores/snes9x2005.prx";

    pspDebugScreenPrintf("[Core] Loading dynamic PRX: %s...\n", prx_path);

    SceUID modid = sceKernelLoadModule(prx_path, 0, NULL);
    if (modid < 0 && is_psp_stub_linked((const void *)kuKernelLoadModule)) {
        modid = kuKernelLoadModule(prx_path, 0, NULL);
    }
    if (modid < 0) {
        pspDebugScreenPrintf("[Fatal] sceKernelLoadModule(%s) failed: 0x%08X\n",
                             prx_path, (unsigned int)modid);
        return 0;
    }

    memset(&g_core_api, 0, sizeof(g_core_api));
    pspra_core_init_args_t init_args;
    init_args.host = &g_core_host;
    init_args.out_api = &g_core_api;
    init_args.host_gp = (uint32_t)_gp;

    pspra_core_init_args_t *init_ptr = &init_args;
    int status = 0;
    int start_res = sceKernelStartModule(modid, sizeof(init_ptr), &init_ptr, &status, NULL);
    if (start_res < 0 ||
        g_core_api.magic != PSPRA_CORE_API_MAGIC ||
        g_core_api.api_version != PSPRA_CORE_API_VERSION) {
        pspDebugScreenPrintf("[Fatal] sceKernelStartModule(%s) failed: 0x%08X\n",
                             prx_path, (unsigned int)start_res);
        sceKernelUnloadModule(modid);
        return 0;
    }

    g_core_modid = modid;
    return 1;
}

static void unload_core_prx(void) {
    if (g_core_modid >= 0) {
        int status = 0;
        sceKernelStopModule(g_core_modid, 0, NULL, &status, NULL);
        sceKernelUnloadModule(g_core_modid);
        g_core_modid = -1;
    }
    memset(&g_core_api, 0, sizeof(g_core_api));
}
#endif

// ============================================================================
// 5. MAIN ENTRY POINT
// ============================================================================
int main(int argc, char *argv[]) {
    (void)argc; (void)argv;

    // 1. Lock PSP CPU/Bus clock to 333/166 MHz for full-speed 60 FPS emulation
    scePowerSetClockFrequency(333, 333, 166);

    setup_callbacks();
    pspDebugScreenInit();
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    sceIoMkdir("roms", 0777);
    sceIoMkdir("saves", 0777);
    sceIoMkdir("cores", 0777);
    sceIoMkdir("system", 0777);
    sceIoMkdir("ra_cache", 0777);

    pspDebugScreenPrintf("==================================================\n");
    pspDebugScreenPrintf("   %s\n", active_core_display_name());
    pspDebugScreenPrintf("==================================================\n");

    // 2. Load runtime configuration from config.ini (auto-generated with defaults if missing)
    pspra_config_load(NULL);
    const pspra_config_t *cfg = pspra_config_get();
    g_video_scale = cfg->video_scale;
    g_bilinear_filter = cfg->video_filter;
    g_show_fps = cfg->show_fps;
    g_button_layout = cfg->button_layout;
    g_active_wifi_profile = cfg->wifi_profile;
    int wifi_connected = 0;

    // 3. Outer Games Library & emulation session loop (supports Close Content / Network Settings)
    int first_session = 1;
    while (g_running) {
        if (!first_session) {
            pspDebugScreenInit();
            pspDebugScreenSetOffset(0);
            pspDebugScreenClear();
            pspDebugScreenSetXY(0, 0);
        }
        first_session = 0;

        char selected_rom_path[256] = {0};
        enum CoreKind selected_kind = g_active_core;
        if (!select_rom_file(selected_rom_path, sizeof(selected_rom_path),
                             &selected_kind, &wifi_connected)) {
            break;
        }
        if (!g_running) {
            break;
        }

        // Reset per-game runtime state
        g_close_content_requested = 0;
        g_sram_ptr = NULL;
        g_sram_size = 0;
        g_sram_checksum = 0;
        g_sram_path[0] = '\0';
        g_rom_basename[0] = '\0';
        g_sram_osd_frames = 0;
        g_status_toast[0] = '\0';
        g_status_toast_frames = 0;
        g_num_mem_descs = 0;
        g_pixel_format = RETRO_PIXEL_FORMAT_0RGB1555;
        g_av_enable = 1 | 2;
        g_clear_frames = 3;
        g_current_fps = 0;
        g_fps_frame_count = 0;
        g_fps_last_us = 0;
        g_audio_buf_idx = 0;
#if defined(CORE_GPSP) || defined(CORE_UNIFIED)
        g_audio_ring_read = 0;
        g_audio_ring_write = 0;
        g_audio_resample_phase = 0;
        g_core_sample_rate = 65536;
#endif

#if defined(CORE_UNIFIED)
        g_active_core = selected_kind;
#endif
        if (g_active_core == CORE_KIND_GBA) {
            g_last_tex_w = 240;
            g_last_tex_h = 160;
            g_core_aspect_ratio = 3.0f / 2.0f;
        } else {
            g_last_tex_w = 256;
            g_last_tex_h = 224;
            g_core_aspect_ratio = 4.0f / 3.0f;
        }

        // Refresh live Wi-Fi connection status (handles WLAN switch off or resume reconnect)
        if (g_wifi_initialized) {
            int ap_state = 0;
            if (sceNetApctlGetState(&ap_state) == 0) {
                wifi_connected = (ap_state == PSP_NET_APCTL_STATE_GOT_IP) ? 1 : 0;
            }
        }

        pspDebugScreenClear();
        pspDebugScreenSetXY(0, 0);
        pspDebugScreenPrintf("==================================================\n");
        pspDebugScreenPrintf("   %s\n", active_core_display_name());
        pspDebugScreenPrintf("==================================================\n");
        if (!wifi_connected) {
            pspDebugScreenPrintf("[Net] Starting game in offline mode.\n");
        }

#if defined(CORE_UNIFIED)
        if (!load_core_prx(g_active_core)) {
            sceKernelDelayThread(3000000);
            continue;
        }
#endif

        extract_rom_basename(selected_rom_path, g_rom_basename, sizeof(g_rom_basename));
        build_sram_path(selected_rom_path, g_sram_path, sizeof(g_sram_path));

        // 4. Query core system info and prepare ROM data / MD5 hash
        struct retro_system_info sys_info;
        memset(&sys_info, 0, sizeof(sys_info));
        core_retro_get_system_info(&sys_info);

        char rom_md5[33] = {0};
        uint8_t *rom_buf = NULL;
        size_t rom_size = 0;

        if (sys_info.need_fullpath) {
            // Core loads ROM directly from path (e.g., gpSP); stream-hash from disk to save RAM
            if (!pspra_compute_file_md5(selected_rom_path, 0, rom_md5)) {
                pspDebugScreenPrintf("[Error] Failed to hash ROM file %s!\n", selected_rom_path);
                sceKernelDelayThread(3000000);
#if defined(CORE_UNIFIED)
                unload_core_prx();
#endif
                continue;
            }
        } else {
            FILE *rom_fp = fopen(selected_rom_path, "rb");
            if (!rom_fp) {
                pspDebugScreenPrintf("[Error] Failed to open %s!\n", selected_rom_path);
                sceKernelDelayThread(3000000);
#if defined(CORE_UNIFIED)
                unload_core_prx();
#endif
                continue;
            }

            fseek(rom_fp, 0, SEEK_END);
            long rom_file_len = ftell(rom_fp);
            fseek(rom_fp, 0, SEEK_SET);

            if (rom_file_len <= 0) {
                fclose(rom_fp);
                pspDebugScreenPrintf("[Error] Invalid ROM file size for %s!\n", selected_rom_path);
                sceKernelDelayThread(3000000);
#if defined(CORE_UNIFIED)
                unload_core_prx();
#endif
                continue;
            }

            rom_size = (size_t)rom_file_len;
            rom_buf = (uint8_t *)malloc(rom_size);
            if (!rom_buf) {
                fclose(rom_fp);
                pspDebugScreenPrintf("[Error] Failed to allocate %u bytes for ROM!\n", (unsigned int)rom_size);
                sceKernelDelayThread(3000000);
#if defined(CORE_UNIFIED)
                unload_core_prx();
#endif
                continue;
            }

            if (fread(rom_buf, 1, rom_size, rom_fp) != rom_size) {
                free(rom_buf);
                fclose(rom_fp);
                pspDebugScreenPrintf("[Error] Failed to read %s into memory!\n", selected_rom_path);
                sceKernelDelayThread(3000000);
#if defined(CORE_UNIFIED)
                unload_core_prx();
#endif
                continue;
            }
            fclose(rom_fp);

            // Compute SNES MD5 hash (stripping 512-byte SMC header if present)
            pspra_compute_snes_md5(rom_buf, rom_size, rom_md5);
        }

        pspDebugScreenPrintf("[ROM] Loaded %s, MD5: %s\n", selected_rom_path, rom_md5);

        // 5. Initialize Libretro callbacks and core
        g_num_mem_descs = 0;
        core_retro_set_environment(environment_cb);
        core_retro_set_video_refresh(video_refresh_cb);
        core_retro_set_audio_sample(audio_sample_cb);
        core_retro_set_audio_sample_batch(audio_sample_batch_cb);
        core_retro_set_input_poll(input_poll_cb);
        core_retro_set_input_state(input_state_cb);
        core_retro_init();

        struct retro_game_info game_info;
        memset(&game_info, 0, sizeof(game_info));
        game_info.path = selected_rom_path;
        game_info.data = rom_buf;
        game_info.size = rom_size;
        game_info.meta = NULL;

        if (!core_retro_load_game(&game_info)) {
            if (rom_buf) {
                free(rom_buf);
            }
            core_deinit();
#if defined(CORE_UNIFIED)
            unload_core_prx();
#endif
            pspDebugScreenPrintf("[Error] retro_load_game failed for %s!\n", selected_rom_path);
            sceKernelDelayThread(3000000);
            continue;
        }

        if (rom_buf) {
            // Snes9x 2005 copies the ROM into its internal Memory.ROM buffer during retro_load_game
            free(rom_buf);
            rom_buf = NULL;
        }

        // Query core A/V geometry and sample rate
        struct retro_system_av_info av_info;
        memset(&av_info, 0, sizeof(av_info));
        core_retro_get_system_av_info(&av_info);
        if (av_info.geometry.base_width > 0 && av_info.geometry.base_height > 0) {
            g_last_tex_w = av_info.geometry.base_width;
            g_last_tex_h = av_info.geometry.base_height;
        }
        if (av_info.geometry.aspect_ratio > 0.0f) {
            g_core_aspect_ratio = av_info.geometry.aspect_ratio;
        }
#if defined(CORE_GPSP) || defined(CORE_UNIFIED)
        if (av_info.timing.sample_rate > 1000.0) {
            g_core_sample_rate = (uint32_t)(av_info.timing.sample_rate + 0.5);
        }
#endif

        // 7. Load battery-backed SRAM (.srm) if available
        load_sram_from_disk(g_sram_path);

        // 8. Register core memory map (multi-bank for GBA IWRAM+EWRAM, or single WRAM for SNES)
        int ra_mem_ready = 0;
        pspra_memory_region_t ra_regions[8];
        size_t ra_num_regions = 0;

        if (g_num_mem_descs > 0) {
            const struct retro_memory_descriptor *iwram_desc = NULL;
            const struct retro_memory_descriptor *ewram_desc = NULL;

            for (unsigned i = 0; i < g_num_mem_descs; i++) {
                if (g_mem_descs[i].ptr == NULL || g_mem_descs[i].len == 0) {
                    continue;
                }
                if (g_mem_descs[i].start == 0x03000000u) {
                    iwram_desc = &g_mem_descs[i];
                } else if (g_mem_descs[i].start == 0x02000000u) {
                    ewram_desc = &g_mem_descs[i];
                }
            }

            if (iwram_desc != NULL && ewram_desc != NULL) {
                // GBA rcheevos virtual layout: 0x000000..0x007FFF = IWRAM, 0x008000..0x047FFF = EWRAM
                ra_regions[ra_num_regions].virtual_start = 0x000000u;
                ra_regions[ra_num_regions].size = (uint32_t)iwram_desc->len;
                ra_regions[ra_num_regions].data = (const uint8_t *)iwram_desc->ptr + iwram_desc->offset;
                ra_num_regions++;

                ra_regions[ra_num_regions].virtual_start = 0x008000u;
                ra_regions[ra_num_regions].size = (uint32_t)ewram_desc->len;
                ra_regions[ra_num_regions].data = (const uint8_t *)ewram_desc->ptr + ewram_desc->offset;
                ra_num_regions++;

                uint8_t *save_ram = (uint8_t *)core_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
                size_t save_ram_size = core_retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
                if (save_ram != NULL && save_ram_size > 0) {
                    uint32_t mapped_save_size = (save_ram_size > 0x10000u) ? 0x10000u : (uint32_t)save_ram_size;
                    ra_regions[ra_num_regions].virtual_start = 0x048000u;
                    ra_regions[ra_num_regions].size = mapped_save_size;
                    ra_regions[ra_num_regions].data = save_ram;
                    ra_num_regions++;
                }
            } else {
                uint32_t vaddr = 0;
                for (unsigned i = 0; i < g_num_mem_descs && ra_num_regions < 8; i++) {
                    if (g_mem_descs[i].ptr == NULL || g_mem_descs[i].len == 0) {
                        continue;
                    }
                    ra_regions[ra_num_regions].virtual_start = vaddr;
                    ra_regions[ra_num_regions].size = (uint32_t)g_mem_descs[i].len;
                    ra_regions[ra_num_regions].data = (const uint8_t *)g_mem_descs[i].ptr + g_mem_descs[i].offset;
                    vaddr += (uint32_t)g_mem_descs[i].len;
                    ra_num_regions++;
                }
            }

            for (size_t i = 0; i < ra_num_regions; i++) {
                pspDebugScreenPrintf("[Core] RA Bank %u: 0x%06X..0x%06X -> %p (%u bytes)\n",
                                     (unsigned int)i,
                                     (unsigned int)ra_regions[i].virtual_start,
                                     (unsigned int)(ra_regions[i].virtual_start + ra_regions[i].size - 1),
                                     (const void *)ra_regions[i].data,
                                     (unsigned int)ra_regions[i].size);
            }
            ra_mem_ready = (ra_num_regions > 0);
        } else {
            uint8_t *wram = (uint8_t *)core_retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
            size_t wram_size = core_retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM);
            pspDebugScreenPrintf("[Core] %s WRAM: %p (%u bytes)\n",
                                 active_core_short_name(), (void *)wram, (unsigned int)wram_size);
            if (wram != NULL && wram_size > 0) {
                ra_regions[0].virtual_start = 0;
                ra_regions[0].size = (uint32_t)wram_size;
                ra_regions[0].data = wram;
                ra_num_regions = 1;
                ra_mem_ready = 1;
            }
        }

        if (wifi_connected && pspra_config_has_valid_credentials() && ra_mem_ready) {
            pspra_net_set_offline_mode(0);
            if (pspra_init_regions(ra_regions, ra_num_regions)) {
                pspra_login(cfg->username, cfg->password);
                pspra_load_game(rom_md5);
            }
        } else if (!wifi_connected && ra_mem_ready && pspra_net_has_offline_cache(rom_md5)) {
            pspra_net_set_offline_mode(1);
            pspDebugScreenPrintf("[OfflineCache] Loading cached Softcore achievements for this ROM...\n");
            if (pspra_init_regions(ra_regions, ra_num_regions)) {
                pspra_login(cfg->username, cfg->password);
                pspra_load_game(rom_md5);
            }
        } else if (!wifi_connected && ra_mem_ready) {
            pspDebugScreenPrintf("[OfflineCache] No cached achievements found for MD5 %s.\n", rom_md5);
            pspDebugScreenPrintf("[OfflineCache] Launch this ROM once while online to cache it.\n");
        }

        // 9. Reserve PSP hardware audio channel
        g_audio_ch = sceAudioChReserve(0, active_audio_samples(), PSP_AUDIO_FORMAT_STEREO);

        // 10. Re-assert 333/166 MHz clock, initialize PSP GU hardware renderer, and enter 60 FPS loop
        scePowerSetClockFrequency(333, 333, 166);
        g_in_gameplay = 1;
        pspra_set_logging_enabled(0);
        psp_home_ctrl_init();
        pspDebugScreenSetOffset(PSP_DEBUG_OFFSCREEN_VRAM_OFFSET);
        memset(PSP_VRAM_BASE, 0, PSP_VRAM_STRIDE * PSP_SCREEN_HEIGHT * 3 * sizeof(uint16_t));
        memset(PSP_TEX_VRAM_ADDR, 0, 512 * 512 * sizeof(uint16_t));
        sceKernelDcacheWritebackAll();

        g_fb_idx = 0;
        g_draw_buffer_rel = (void *)g_fb_offsets[0];
        g_frame_pending_swap = 0;
        sceGuInit();
        sceGuStart(GU_DIRECT, gu_list);
        sceGuDrawBuffer(GU_PSM_5650, (void *)g_fb_offsets[0], 512);
        sceGuDispBuffer(480, 272, (void *)g_fb_offsets[1], 512);
        sceGuOffset(2048 - (480 / 2), 2048 - (272 / 2));
        sceGuViewport(2048, 2048, 480, 272);
        sceGuScissor(0, 0, 480, 272);
        sceGuEnable(GU_SCISSOR_TEST);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuFinish();
        sceGuSync(0, 0);
        sceDisplayWaitVblankStart();
        sceGuDisplay(GU_TRUE);
        sceDisplaySetFrameBuf((void *)((uintptr_t)PSP_VRAM_BASE + g_fb_offsets[1]),
                              PSP_VRAM_STRIDE, PSP_DISPLAY_PIXEL_FORMAT_565,
                              PSP_DISPLAY_SETBUF_NEXTFRAME);

        uint32_t target_us = sceKernelGetSystemTimeLow();
        uint32_t prev_raw_btns = read_buttons_with_home();
        int skip_count = 0;
        int sram_check_counter = 0;

        while (g_running && !g_close_content_requested) {
            // Handle PSP Standby / Sleep: flush SRAM safely and pause emulation until resume
            if (g_system_suspending) {
                if (g_sram_ptr != NULL && g_sram_size > 0) {
                    save_sram_to_disk(g_sram_path);
                }
                while (g_running && g_system_suspending) {
                    sceKernelDelayThread(50 * 1000);
                }
                target_us = sceKernelGetSystemTimeLow();
                skip_count = 0;
                g_fps_frame_count = 0;
                g_fps_last_us = target_us;
                continue;
            }

            // Handle post-resume hardware settle and silent background Wi-Fi reconnection
            if (g_system_resumed) {
                target_us = sceKernelGetSystemTimeLow();
                skip_count = 0;
                g_fps_frame_count = 0;
                g_fps_last_us = target_us;
            }
            handle_system_resume_and_wifi();

            uint32_t raw_btns = read_buttons_with_home();
            uint32_t home_pressed = (raw_btns & ~prev_raw_btns) & PSP_CTRL_HOME;
            prev_raw_btns = raw_btns;

            if (home_pressed) {
                run_home_menu();
                g_frame_pending_swap = 0;
                prev_raw_btns = read_buttons_with_home();
                sceDisplayWaitVblankStart();
                target_us = sceKernelGetSystemTimeLow();
                skip_count = 0;
                if (!g_running || g_close_content_requested) {
                    break;
                }
                continue;
            }

            target_us += 16683; // PSP LCD VBlank period (~59.94 Hz)

            if (g_status_toast_frames > 0) {
                g_status_toast_frames--;
            }
            if (g_sram_osd_frames > 0) {
                g_sram_osd_frames--;
            }

            core_retro_run();
            pspra_update_frame();

            // Periodic SRAM dirty check every 300 frames (5 seconds at 60 FPS)
            sram_check_counter++;
            if (sram_check_counter >= 300) {
                sram_check_counter = 0;
                if (g_sram_ptr != NULL && g_sram_size > 0) {
                    uint32_t cur_sum = compute_sram_checksum(g_sram_ptr, g_sram_size);
                    if (cur_sum != g_sram_checksum) {
                        if (save_sram_to_disk(g_sram_path)) {
                            g_sram_osd_frames = 90;
                        }
                    }
                }
            }

            uint32_t now_us = sceKernelGetSystemTimeLow();
            int32_t ahead_us = (int32_t)(target_us - now_us);

            if (ahead_us > 200) {
                g_av_enable = 1 | 2;
                skip_count = 0;
                if (g_frame_pending_swap) {
                    present_frame_vsync(1);
                    g_frame_pending_swap = 0;
                } else {
                    sceDisplayWaitVblankStart();
                }
                // Phase-lock frame pacing to hardware VBlank so swaps never drift mid-scanline
                target_us = sceKernelGetSystemTimeLow();
            } else {
                if (g_frame_pending_swap) {
                    // Triple-buffered NEXTFRAME flip: still 100% tear-free without stalling to 30 FPS
                    present_frame_vsync(0);
                    g_frame_pending_swap = 0;
                }
                int32_t behind_us = -ahead_us;
                if (behind_us > 2000 && skip_count < 2) {
                    // Skip PPU rendering for 1 frame so CPU/APU/RA stay locked at 60 Hz
                    g_av_enable = 2;
                    skip_count++;
                } else {
                    g_av_enable = 1 | 2;
                    skip_count = 0;
                }
                if (behind_us > 50000) {
                    target_us = now_us;
                }
            }

            // Exit combo: L + R + START + SELECT
            if ((g_pad.Buttons & EXIT_COMBO_MASK) == EXIT_COMBO_MASK) {
                save_sram_to_disk(g_sram_path);
                g_running = 0;
            }
        }

        // 11. Per-session teardown: flush SRAM, unload RA game, stop GU/audio, unload core/PRX
        g_in_gameplay = 0;
        psp_home_ctrl_shutdown();
        save_sram_to_disk(g_sram_path);
        g_sram_ptr = NULL;
        g_sram_size = 0;

        pspra_unload_game();
        pspra_set_logging_enabled(1);

        sceGuSync(0, 0);
        sceGuDisplay(GU_FALSE);
        sceGuTerm();

        if (g_audio_ch >= 0) {
            sceAudioChRelease(g_audio_ch);
            g_audio_ch = -1;
        }

        core_unload_game();
        core_deinit();
#if defined(CORE_UNIFIED)
        unload_core_prx();
#endif
    }

    // 12. Final application shutdown
    pspra_destroy();
    psp_wifi_shutdown();

    sceKernelExitGame();
    return 0;
}
