#ifndef PSP_OSK_H
#define PSP_OSK_H

#include <stddef.h>

/**
 * Displays Sony's native PSP On-Screen Keyboard (sceUtilityOsk) for single-line text input.
 *
 * @param title        Prompt description shown above the input box (ASCII/UTF-8).
 * @param initial_text Optional pre-filled text (may be NULL or empty).
 * @param out_buf      Destination buffer for the resulting ASCII/UTF-8 string.
 * @param out_buf_size Capacity of out_buf in bytes (including NUL terminator).
 *
 * @return 1 if the user confirmed a new/changed string (PSP_UTILITY_OSK_RESULT_CHANGED),
 *         0 if unchanged, cancelled, or on error.
 */
int psp_osk_input(const char *title, const char *initial_text,
                  char *out_buf, size_t out_buf_size);

#endif /* PSP_OSK_H */
