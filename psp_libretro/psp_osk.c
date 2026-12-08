#include "psp_osk.h"

#include <pspkernel.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <psputility.h>
#include <string.h>

#define OSK_MAX_CHARS 64
#define OSK_BUF_LEN   (OSK_MAX_CHARS + 1)

/* 16-byte aligned static buffers required by sceUtilityOsk and sceGu DMA */
static unsigned int __attribute__((aligned(16))) s_osk_gu_list[2048];
static SceUtilityOskParams __attribute__((aligned(16))) s_osk_params;
static SceUtilityOskData   __attribute__((aligned(16))) s_osk_data;
static unsigned short      __attribute__((aligned(16))) s_osk_desc[OSK_BUF_LEN];
static unsigned short      __attribute__((aligned(16))) s_osk_intext[OSK_BUF_LEN];
static unsigned short      __attribute__((aligned(16))) s_osk_outtext[OSK_BUF_LEN];

/* Convert an ASCII/UTF-8 C string into a NUL-terminated UTF-16LE buffer */
static void utf8_to_utf16le(const char *src, unsigned short *dst, size_t max_chars) {
    size_t i = 0;
    if (src) {
        while (*src != '\0' && i < max_chars) {
            unsigned char c = (unsigned char)*src++;
            if (c < 0x80u) {
                dst[i++] = (unsigned short)c;
            } else if ((c & 0xE0u) == 0xC0u && (src[0] & 0xC0u) == 0x80u) {
                unsigned short cp = (unsigned short)(((c & 0x1Fu) << 6) | ((unsigned char)src[0] & 0x3Fu));
                src++;
                dst[i++] = cp;
            } else if ((c & 0xF0u) == 0xE0u &&
                       (src[0] & 0xC0u) == 0x80u &&
                       (src[1] & 0xC0u) == 0x80u) {
                unsigned short cp = (unsigned short)(((c & 0x0Fu) << 12) |
                                                     (((unsigned char)src[0] & 0x3Fu) << 6) |
                                                     ((unsigned char)src[1] & 0x3Fu));
                src += 2;
                dst[i++] = cp;
            } else {
                dst[i++] = '?';
            }
        }
    }
    dst[i] = 0;
}

/* Convert a NUL-terminated UTF-16LE buffer back into an ASCII/UTF-8 C string */
static void utf16le_to_utf8(const unsigned short *src, char *dst, size_t dst_cap) {
    if (!dst || dst_cap == 0) {
        return;
    }
    size_t out_pos = 0;
    if (src) {
        for (size_t i = 0; i < OSK_MAX_CHARS && src[i] != 0; i++) {
            unsigned short cp = src[i];
            if (cp < 0x80u) {
                if (out_pos + 1 >= dst_cap) break;
                dst[out_pos++] = (char)cp;
            } else if (cp < 0x800u) {
                if (out_pos + 2 >= dst_cap) break;
                dst[out_pos++] = (char)(0xC0u | (cp >> 6));
                dst[out_pos++] = (char)(0x80u | (cp & 0x3Fu));
            } else {
                if (out_pos + 3 >= dst_cap) break;
                dst[out_pos++] = (char)(0xE0u | (cp >> 12));
                dst[out_pos++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                dst[out_pos++] = (char)(0x80u | (cp & 0x3Fu));
            }
        }
    }
    dst[out_pos] = '\0';
}

int psp_osk_input(const char *title, const char *initial_text,
                  char *out_buf, size_t out_buf_size) {
    if (!out_buf || out_buf_size == 0) {
        return 0;
    }

    memset(&s_osk_params, 0, sizeof(s_osk_params));
    memset(&s_osk_data, 0, sizeof(s_osk_data));
    memset(s_osk_desc, 0, sizeof(s_osk_desc));
    memset(s_osk_intext, 0, sizeof(s_osk_intext));
    memset(s_osk_outtext, 0, sizeof(s_osk_outtext));

    utf8_to_utf16le(title ? title : "Enter Text", s_osk_desc, OSK_MAX_CHARS);
    utf8_to_utf16le(initial_text ? initial_text : "", s_osk_intext, OSK_MAX_CHARS);

    int max_input = OSK_MAX_CHARS;
    if ((int)(out_buf_size - 1) < max_input) {
        max_input = (int)(out_buf_size - 1);
    }

    s_osk_data.language      = PSP_UTILITY_OSK_LANGUAGE_ENGLISH;
    s_osk_data.inputtype     = PSP_UTILITY_OSK_INPUTTYPE_ALL;
    s_osk_data.lines         = 1;
    s_osk_data.desc          = s_osk_desc;
    s_osk_data.intext        = s_osk_intext;
    s_osk_data.outtextlength = OSK_MAX_CHARS;
    s_osk_data.outtext       = s_osk_outtext;
    s_osk_data.outtextlimit  = max_input;

    int button_swap = PSP_UTILITY_ACCEPT_CROSS;
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_BUTTON_SWAP, &button_swap);

    s_osk_params.base.size           = sizeof(SceUtilityOskParams);
    s_osk_params.base.language       = PSP_SYSTEMPARAM_LANGUAGE_ENGLISH;
    s_osk_params.base.buttonSwap     = button_swap;
    s_osk_params.base.graphicsThread = 17;
    s_osk_params.base.accessThread   = 19;
    s_osk_params.base.fontThread     = 18;
    s_osk_params.base.soundThread    = 16;
    s_osk_params.datacount           = 1;
    s_osk_params.data                = &s_osk_data;

    /* Initialize sceGu with 32-bit double buffers so Sony's OSK renders smoothly */
    sceGuInit();
    sceGuStart(GU_DIRECT, s_osk_gu_list);
    sceGuDrawBuffer(GU_PSM_8888, (void *)0, 512);
    sceGuDispBuffer(480, 272, (void *)(512 * 272 * 4), 512);
    sceGuOffset(2048 - (480 / 2), 2048 - (272 / 2));
    sceGuViewport(2048, 2048, 480, 272);
    sceGuScissor(0, 0, 480, 272);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);

    if (sceUtilityOskInitStart(&s_osk_params) < 0) {
        sceGuDisplay(GU_FALSE);
        sceGuTerm();
        pspDebugScreenInit();
        pspDebugScreenSetOffset(0);
        return 0;
    }

    int done = 0;
    while (!done) {
        sceGuStart(GU_DIRECT, s_osk_gu_list);
        sceGuClearColor(0xFF281C14);
        sceGuClear(GU_COLOR_BUFFER_BIT);
        sceGuFinish();
        sceGuSync(0, 0);

        switch (sceUtilityOskGetStatus()) {
            case PSP_UTILITY_DIALOG_VISIBLE:
                sceUtilityOskUpdate(1);
                break;
            case PSP_UTILITY_DIALOG_QUIT:
                sceUtilityOskShutdownStart();
                break;
            case PSP_UTILITY_DIALOG_FINISHED:
            case PSP_UTILITY_DIALOG_NONE:
                done = 1;
                break;
            default:
                break;
        }

        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    }

    sceGuDisplay(GU_FALSE);
    sceGuTerm();

    /* Restore pspDebugScreen for the ROM browser / setup menu */
    pspDebugScreenInit();
    pspDebugScreenSetOffset(0);

    if (s_osk_data.result == PSP_UTILITY_OSK_RESULT_CHANGED) {
        utf16le_to_utf8(s_osk_outtext, out_buf, out_buf_size);
        return 1;
    }

    return 0;
}
