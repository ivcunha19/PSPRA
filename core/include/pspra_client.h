#ifndef PSPRA_CLIENT_H
#define PSPRA_CLIENT_H

#include <stddef.h>
#include <stdint.h>

// Describes a contiguous emulated memory region mapped into rcheevos virtual address space
typedef struct {
    uint32_t virtual_start;
    uint32_t size;
    const uint8_t* data;
} pspra_memory_region_t;

// 1. Initializes rcheevos and stores the pointer to a single contiguous emulator RAM buffer
int pspra_init(uint8_t* ram_pointer, uint32_t ram_size);

// 1b. Initializes rcheevos with multiple non-contiguous memory regions (e.g., GBA IWRAM + EWRAM)
int pspra_init_regions(const pspra_memory_region_t* regions, size_t num_regions);

// 2. Logs in using the username and password (or API token)
void pspra_login(const char* username, const char* password);

// 2b. Tests login with the supplied credentials (logging out any active user first)
// Returns 1 on success, 0 on failure, and writes a human-readable message to out_status.
int pspra_test_login(const char* username, const char* password,
                     char* out_status, size_t out_status_cap);

// 3. Loads game achievements using the ROM's MD5 hash
void pspra_load_game(const char* rom_hash);

// 3b. Unloads the currently active game from rcheevos while keeping the session alive
void pspra_unload_game(void);

// 4. Must be called 60 times per second (once per frame) to evaluate RAM
void pspra_update_frame(void);

// 5. Shuts down the client and frees memory when closing the game
void pspra_destroy(void);

// 6. Computes the MD5 hash of an SNES ROM in memory (stripping 512-byte SMC header if present)
void pspra_compute_snes_md5(const uint8_t* rom_buf, size_t rom_size, char out_hex[33]);

// 6b. Computes the MD5 hash of a ROM file on disk by streaming chunks
int pspra_compute_file_md5(const char* filepath, int strip_smc_header, char out_hex[33]);

// 7. Returns the active OSD achievement notification string (or NULL if inactive)
const char* pspra_get_active_notification(void);

// Summary entry for a single achievement in the loaded game
typedef struct {
    unsigned id;
    char title[64];
    char description[160];
    unsigned points;
    int unlocked;    // 1 if unlocked, 0 if locked
    int is_missable; // 1 if RC_CLIENT_ACHIEVEMENT_TYPE_MISSABLE
} pspra_achievement_info_t;

// 8. Populates out_list with promoted achievements for the loaded game
int pspra_get_achievements(pspra_achievement_info_t* out_list, int max_count,
                           int* out_unlocked_count, int* out_total_points,
                           int* out_earned_points);

// 9. Queries game metadata/hardcore state and notifies rcheevos of resets
const char* pspra_get_game_title(void);
int pspra_is_hardcore_enabled(void);
void pspra_reset(void);

// 10. Controls verbose console/debug-screen logging (disable during gameplay on PSP)
void pspra_set_logging_enabled(int enabled);
int pspra_is_logging_enabled(void);

#endif