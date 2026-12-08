#include <stdio.h>
#include <string.h>
#include "md5.h"
#include "rc_client.h"
#include "pspra_config.h"
#include "pspra_net.h"
#include "pspra_client.h"

// Platform-agnostic logging and delay macros (Terminal on Linux, LCD Screen on PSP)
#ifdef __PSP__
#include <pspkernel.h>
#include <pspdebug.h>
#include <pspctrl.h>
#define PSPRA_LOG(...) do { if (pspra_is_logging_enabled()) pspDebugScreenPrintf(__VA_ARGS__); } while (0)
#define PSPRA_DELAY_US(us) sceKernelDelayThread(us)
#else
#include <unistd.h>
#define PSPRA_LOG(...) do { if (pspra_is_logging_enabled()) printf(__VA_ARGS__); } while (0)
#define PSPRA_DELAY_US(us) usleep(us)
#endif

// Set to 1 during fake RAM tests (blocks server unlocks).
// Set to 0 when playing real games to save Softcore unlocks to your RA profile!
#ifndef PSPRA_SPECTATOR_MODE
#define PSPRA_SPECTATOR_MODE 0
#endif

#define PSPRA_MAX_MEMORY_REGIONS 8

static rc_client_t*          g_client = NULL;
static pspra_memory_region_t g_memory_regions[PSPRA_MAX_MEMORY_REGIONS];
static size_t                g_num_memory_regions = 0;

static volatile int g_login_complete = 0;
static volatile int g_load_game_complete = 0;
static int  g_last_login_result = RC_OK;
static char g_last_login_error[128] = {0};
static char g_last_login_user[64] = {0};

static char g_notification_text[128] = {0};
static int  g_notification_frames = 0;
static unsigned g_active_ach_count = 0;
static unsigned g_ra_frame_divider = 0;
static volatile int g_logging_enabled = 1;

// ============================================================================
// 0. INTERNAL RCHEEVOS LOGGER CALLBACK
// ============================================================================
static void pspra_log_message(const char* message, const rc_client_t* client) {
    (void)client;
    PSPRA_LOG("[rcheevos] %s\n", message);
}

void pspra_set_logging_enabled(int enabled) {
    g_logging_enabled = enabled ? 1 : 0;
    if (g_client) {
        if (g_logging_enabled) {
            rc_client_enable_logging(g_client, RC_CLIENT_LOG_LEVEL_INFO, pspra_log_message);
        } else {
            rc_client_enable_logging(g_client, RC_CLIENT_LOG_LEVEL_NONE, NULL);
        }
    }
}

int pspra_is_logging_enabled(void) {
    return g_logging_enabled ? 1 : 0;
}

// ============================================================================
// 1. MEMORY READ CALLBACK
// ============================================================================
static const pspra_memory_region_t* pspra_find_region(uint32_t address) {
    for (size_t i = 0; i < g_num_memory_regions; i++) {
        const pspra_memory_region_t* r = &g_memory_regions[i];
        if (r->data != NULL && address >= r->virtual_start &&
            (address - r->virtual_start) < r->size) {
            return r;
        }
    }
    return NULL;
}

static uint32_t pspra_read_memory(uint32_t address, uint8_t* buffer,
                                  uint32_t num_bytes, rc_client_t* client) {
    (void)client;

    if (!buffer || num_bytes == 0 || g_num_memory_regions == 0) {
        return 0;
    }

    const pspra_memory_region_t* r = NULL;
    const pspra_memory_region_t* r0 = &g_memory_regions[0];
    if (address >= r0->virtual_start && (address - r0->virtual_start) < r0->size && r0->data != NULL) {
        r = r0;
    } else if (g_num_memory_regions > 1) {
        const pspra_memory_region_t* r1 = &g_memory_regions[1];
        if (address >= r1->virtual_start && (address - r1->virtual_start) < r1->size && r1->data != NULL) {
            r = r1;
        } else if (g_num_memory_regions > 2) {
            r = pspra_find_region(address);
        }
    }

    if (!r) {
        return 0;
    }

    uint32_t offset = address - r->virtual_start;
    uint32_t avail = r->size - offset;
    if (num_bytes <= avail) {
        const uint8_t* src = &r->data[offset];
        switch (num_bytes) {
            case 1:
                buffer[0] = src[0];
                return 1;
            case 2:
                buffer[0] = src[0];
                buffer[1] = src[1];
                return 2;
            case 4:
                buffer[0] = src[0];
                buffer[1] = src[1];
                buffer[2] = src[2];
                buffer[3] = src[3];
                return 4;
            default:
                memcpy(buffer, src, num_bytes);
                return num_bytes;
        }
    }

    // Fallback for reads that cross a boundary between adjacent memory regions
    uint32_t bytes_read = 0;
    while (bytes_read < num_bytes) {
        const pspra_memory_region_t* br = pspra_find_region(address + bytes_read);
        if (!br) {
            break;
        }
        buffer[bytes_read] = br->data[(address + bytes_read) - br->virtual_start];
        bytes_read++;
    }
    return bytes_read;
}

// ============================================================================
// 2. EVENT HANDLER CALLBACK
// ============================================================================
static void pspra_event_handler(const rc_client_event_t* event, rc_client_t* client) {
    (void)client;

    switch (event->type) {
        case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
            snprintf(g_notification_text, sizeof(g_notification_text),
                     "ACHIEVEMENT UNLOCKED: %s (%u pts)",
                     event->achievement->title,
                     event->achievement->points);
            g_notification_frames = 240;

            PSPRA_LOG("\n**************************************************\n");
            PSPRA_LOG("[PSPRA] ACHIEVEMENT UNLOCKED: %s\n", event->achievement->title);
            PSPRA_LOG("[PSPRA] Description: %s (%u pts)\n", 
                      event->achievement->description, 
                      event->achievement->points);
            PSPRA_LOG("**************************************************\n\n");
            break;

        case RC_CLIENT_EVENT_GAME_COMPLETED:
            PSPRA_LOG("[PSPRA] MASTERED! All achievements unlocked!\n");
            break;

        default:
            break;
    }
}

// ============================================================================
// 3. LOGIN CALLBACK
// ============================================================================
static void pspra_login_callback(int result, const char* error_message, 
                                 rc_client_t* client, void* userdata) {
    (void)userdata;

    g_last_login_result = result;
    if (result != RC_OK) {
        snprintf(g_last_login_error, sizeof(g_last_login_error), "%s",
                 (error_message && error_message[0] != '\0') ? error_message : "Authentication failed");
        g_last_login_user[0] = '\0';
        PSPRA_LOG("[PSPRA] Login failed: %s\n", g_last_login_error);
        g_login_complete = 1;
        return;
    }

    g_last_login_error[0] = '\0';
    const rc_client_user_t* user = rc_client_get_user_info(client);
    if (user) {
        snprintf(g_last_login_user, sizeof(g_last_login_user), "%s", user->display_name);
        PSPRA_LOG("[PSPRA] Logged in as %s (Score: %u pts)\n",
                  user->display_name,
                  pspra_config_get()->hardcore_mode ? user->score : user->score_casual);
    }

    g_login_complete = 1;
}

// ============================================================================
// 4. LOAD GAME CALLBACK
// ============================================================================
static void pspra_load_game_callback(int result, const char* error_message, 
                                     rc_client_t* client, void* userdata) {
    (void)userdata;

    if (result != RC_OK) {
        PSPRA_LOG("[PSPRA] Failed to load game: %s\n", error_message);
        g_load_game_complete = 1;
        return;
    }

#if PSPRA_SPECTATOR_MODE
    // Enabled AFTER startsession so triggers are active locally, but not sent to server
    rc_client_set_spectator_mode_enabled(client, 1);
    PSPRA_LOG("[PSPRA] Safety: Spectator Mode ENABLED (local triggers only).\n");
#endif

    const rc_client_game_t* game = rc_client_get_game_info(client);
    if (game) {
        rc_client_user_game_summary_t summary;
        rc_client_get_user_game_summary(client, &summary);

        g_active_ach_count =
            (summary.num_promoted_achievements >= summary.num_unlocked_achievements)
                ? (summary.num_promoted_achievements - summary.num_unlocked_achievements)
                : summary.num_promoted_achievements;
        g_ra_frame_divider = 0;

        PSPRA_LOG("[PSPRA] Game loaded: %s (ID: %u)\n", game->title, game->id);
        PSPRA_LOG("[PSPRA] Progress: %u/%u achievements (%u/%u pts)\n",
                  summary.num_unlocked_achievements,
                  summary.num_promoted_achievements,
                  summary.points_unlocked,
                  summary.points_available);
        if (g_active_ach_count > 80) {
            PSPRA_LOG("[PSPRA] Large set (%u active): using 30 Hz evaluation for 60 FPS.\n",
                      g_active_ach_count);
        }
    }

    g_load_game_complete = 1;
}

// ============================================================================
// 5. PUBLIC API FUNCTIONS
// ============================================================================
int pspra_init_regions(const pspra_memory_region_t* regions, size_t num_regions) {
    g_num_memory_regions = 0;
    memset(g_memory_regions, 0, sizeof(g_memory_regions));

    if (regions && num_regions > 0) {
        size_t count = (num_regions > PSPRA_MAX_MEMORY_REGIONS)
                           ? PSPRA_MAX_MEMORY_REGIONS
                           : num_regions;
        for (size_t i = 0; i < count; i++) {
            if (regions[i].data != NULL && regions[i].size > 0) {
                g_memory_regions[g_num_memory_regions++] = regions[i];
            }
        }
    }

    if (g_client) {
        rc_client_set_hardcore_enabled(g_client, pspra_config_get()->hardcore_mode ? 1 : 0);
        if (g_logging_enabled) {
            rc_client_enable_logging(g_client, RC_CLIENT_LOG_LEVEL_INFO, pspra_log_message);
        } else {
            rc_client_enable_logging(g_client, RC_CLIENT_LOG_LEVEL_NONE, NULL);
        }
        return 1;
    }

    if (!pspra_net_init()) {
        PSPRA_LOG("[PSPRA] Error: Failed to initialize async network subsystem.\n");
        g_num_memory_regions = 0;
        return 0;
    }

    g_client = rc_client_create(pspra_read_memory, pspra_server_call);
    if (!g_client) {
        PSPRA_LOG("[PSPRA] Error: Failed to initialize rc_client.\n");
        pspra_net_shutdown();
        g_num_memory_regions = 0;
        return 0;
    }

    rc_client_enable_logging(g_client, RC_CLIENT_LOG_LEVEL_INFO, pspra_log_message);
    rc_client_set_event_handler(g_client, pspra_event_handler);

    // Sync Hardcore mode preference from config.ini
    rc_client_set_hardcore_enabled(g_client, pspra_config_get()->hardcore_mode ? 1 : 0);

    // Disable Encore Mode so already-unlocked achievements do not consume CPU every frame
    rc_client_set_encore_mode_enabled(g_client, 0);

    return 1;
}

int pspra_init(uint8_t* ram_pointer, uint32_t ram_size) {
    pspra_memory_region_t region;
    region.virtual_start = 0;
    region.size = ram_size;
    region.data = ram_pointer;
    return pspra_init_regions(&region, (ram_pointer != NULL && ram_size > 0) ? 1 : 0);
}

static int pspra_wait_with_cancel(volatile int* flag, const char* op_name, int timeout_ms) {
    int elapsed_ms = 0;
#ifdef __PSP__
    SceCtrlData pad;
#endif
    while (!(*flag)) {
        pspra_net_process_completed();
        if (*flag) {
            return 1;
        }
#ifdef __PSP__
        memset(&pad, 0, sizeof(pad));
        sceCtrlPeekBufferPositive(&pad, 1);
        if (pad.Buttons & PSP_CTRL_CIRCLE) {
            PSPRA_LOG("[PSPRA] %s cancelled by user ([O]). Continuing...\n", op_name);
            return 0;
        }
#endif
        if (elapsed_ms >= timeout_ms) {
            PSPRA_LOG("[PSPRA] %s timed out after %d s. Continuing...\n",
                      op_name, timeout_ms / 1000);
            return 0;
        }
        PSPRA_DELAY_US(10000);
        elapsed_ms += 10;
    }
    return 1;
}

void pspra_login(const char* username, const char* password) {
    if (!g_client) return;

    const rc_client_user_t* existing_user = rc_client_get_user_info(g_client);
    if (existing_user != NULL) {
        PSPRA_LOG("[PSPRA] Already logged in as %s\n", existing_user->display_name);
        return;
    }

    g_login_complete = 0;
    PSPRA_LOG("[PSPRA] Logging in as '%s'... (press [O] to skip)\n", username);
    rc_client_async_handle_t* handle =
        rc_client_begin_login_with_password(g_client, username, password, pspra_login_callback, NULL);

    if (!pspra_wait_with_cancel(&g_login_complete, "Login", 20000)) {
        if (handle) {
            rc_client_abort_async(g_client, handle);
        }
    }
}

int pspra_test_login(const char* username, const char* password,
                     char* out_status, size_t out_status_cap) {
    if (!username || username[0] == '\0' || !password || password[0] == '\0') {
        if (out_status && out_status_cap > 0) {
            snprintf(out_status, out_status_cap, "Error: Username and password are required.");
        }
        return 0;
    }

    if (!g_client) {
        if (!pspra_init_regions(NULL, 0)) {
            if (out_status && out_status_cap > 0) {
                snprintf(out_status, out_status_cap, "Error: Failed to initialize rcheevos client.");
            }
            return 0;
        }
    }

    if (rc_client_get_user_info(g_client) != NULL) {
        rc_client_logout(g_client);
    }

    rc_client_set_hardcore_enabled(g_client, pspra_config_get()->hardcore_mode ? 1 : 0);
    pspra_net_set_offline_mode(0);

    g_login_complete = 0;
    g_last_login_result = RC_LOGIN_REQUIRED;
    g_last_login_error[0] = '\0';
    g_last_login_user[0] = '\0';

    rc_client_async_handle_t* handle =
        rc_client_begin_login_with_password(g_client, username, password, pspra_login_callback, NULL);

    if (!pspra_wait_with_cancel(&g_login_complete, "Login", 20000)) {
        if (handle) {
            rc_client_abort_async(g_client, handle);
        }
        if (out_status && out_status_cap > 0) {
            snprintf(out_status, out_status_cap, "Login timed out or cancelled.");
        }
        return 0;
    }

    if (g_last_login_result == RC_OK) {
        if (out_status && out_status_cap > 0) {
            snprintf(out_status, out_status_cap, "Logged in as %s!",
                     (g_last_login_user[0] != '\0') ? g_last_login_user : username);
        }
        return 1;
    }

    if (out_status && out_status_cap > 0) {
        snprintf(out_status, out_status_cap, "Login failed: %s",
                 (g_last_login_error[0] != '\0') ? g_last_login_error : "Unknown error");
    }
    return 0;
}

void pspra_load_game(const char* rom_hash) {
    if (!g_client) return;

    g_load_game_complete = 0;
    rc_client_set_hardcore_enabled(g_client, 0);
    PSPRA_LOG("[PSPRA] Loading game data for hash '%s'... (press [O] to skip)\n", rom_hash);
    rc_client_async_handle_t* handle =
        rc_client_begin_load_game(g_client, rom_hash, pspra_load_game_callback, NULL);

    if (!pspra_wait_with_cancel(&g_load_game_complete, "Game load", 20000)) {
        if (handle) {
            rc_client_abort_async(g_client, handle);
        }
    }
}

void pspra_unload_game(void) {
    if (g_client) {
        rc_client_unload_game(g_client);
    }

    g_active_ach_count = 0;
    g_ra_frame_divider = 0;
    g_notification_frames = 0;
    g_notification_text[0] = '\0';
    g_num_memory_regions = 0;
    memset(g_memory_regions, 0, sizeof(g_memory_regions));
}

void pspra_update_frame(void) {
    if (g_notification_frames > 0) {
        g_notification_frames--;
    }

    if (g_client) {
        pspra_net_process_completed();
        if (g_active_ach_count > 80) {
            g_ra_frame_divider ^= 1u;
            if (g_ra_frame_divider == 0) {
                rc_client_do_frame(g_client);
            }
        } else {
            rc_client_do_frame(g_client);
        }
    }
}

void pspra_destroy(void) {
    if (g_client) {
        rc_client_destroy(g_client);
        g_client = NULL;
    }

    g_active_ach_count = 0;
    g_ra_frame_divider = 0;

    g_num_memory_regions = 0;
    memset(g_memory_regions, 0, sizeof(g_memory_regions));
    pspra_net_shutdown();
}

static void md5_digest_to_hex(const md5_byte_t digest[16], char out_hex[33]) {
    for (int i = 0; i < 16; i++) {
        snprintf(&out_hex[i * 2], 3, "%02x", digest[i]);
    }
    out_hex[32] = '\0';
}

void pspra_compute_snes_md5(const uint8_t* rom_buf, size_t rom_size, char out_hex[33]) {
    if (!rom_buf || !out_hex) {
        if (out_hex) {
            out_hex[0] = '\0';
        }
        return;
    }

    if ((rom_size % 1024) == 512 && rom_size > 512) {
        rom_buf += 512;
        rom_size -= 512;
    }

    md5_state_t state;
    md5_byte_t digest[16];
    md5_init(&state);
    md5_append(&state, (const md5_byte_t*)rom_buf, (int)rom_size);
    md5_finish(&state, digest);

    md5_digest_to_hex(digest, out_hex);
}

int pspra_compute_file_md5(const char* filepath, int strip_smc_header, char out_hex[33]) {
    if (!filepath || !out_hex) {
        if (out_hex) {
            out_hex[0] = '\0';
        }
        return 0;
    }
    out_hex[0] = '\0';

    FILE* fp = fopen(filepath, "rb");
    if (!fp) {
        return 0;
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return 0;
    }
    long file_len = ftell(fp);
    if (file_len <= 0) {
        fclose(fp);
        return 0;
    }

    long start_offset = 0;
    if (strip_smc_header && (file_len % 1024) == 512 && file_len > 512) {
        start_offset = 512;
    }
    if (fseek(fp, start_offset, SEEK_SET) != 0) {
        fclose(fp);
        return 0;
    }

    uint8_t chunk[4096];
    md5_state_t state;
    md5_byte_t digest[16];
    md5_init(&state);

    size_t nread;
    while ((nread = fread(chunk, 1, sizeof(chunk), fp)) > 0) {
        md5_append(&state, (const md5_byte_t*)chunk, (int)nread);
    }
    int read_err = ferror(fp);
    fclose(fp);

    if (read_err) {
        return 0;
    }

    md5_finish(&state, digest);
    md5_digest_to_hex(digest, out_hex);
    return 1;
}

const char* pspra_get_active_notification(void) {
    if (g_notification_frames > 0 && g_notification_text[0] != '\0') {
        return g_notification_text;
    }
    return NULL;
}

int pspra_get_achievements(pspra_achievement_info_t* out_list, int max_count,
                           int* out_unlocked_count, int* out_total_points,
                           int* out_earned_points) {
    if (out_unlocked_count) *out_unlocked_count = 0;
    if (out_total_points) *out_total_points = 0;
    if (out_earned_points) *out_earned_points = 0;

    if (!g_client) {
        return 0;
    }

    const rc_client_game_t* game = rc_client_get_game_info(g_client);
    if (!game || game->id == 0 || !rc_client_has_achievements(g_client)) {
        return 0;
    }

    rc_client_achievement_list_t* list = rc_client_create_achievement_list(
        g_client,
        RC_CLIENT_ACHIEVEMENT_CATEGORY_PROMOTED,
        RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_PROGRESS);
    if (!list) {
        return 0;
    }

    const uint8_t unlock_mask = rc_client_get_hardcore_enabled(g_client)
                                    ? RC_CLIENT_ACHIEVEMENT_UNLOCKED_HARDCORE
                                    : RC_CLIENT_ACHIEVEMENT_UNLOCKED_BOTH;

    int populated = 0;
    int unlocked_count = 0;
    int total_points = 0;
    int earned_points = 0;

    for (uint32_t b = 0; b < list->num_buckets; b++) {
        const rc_client_achievement_bucket_t* bucket = &list->buckets[b];
        for (uint32_t a = 0; a < bucket->num_achievements; a++) {
            const rc_client_achievement_t* ach = bucket->achievements[a];
            if (!ach) {
                continue;
            }

            const int is_unlocked = ((ach->unlocked & unlock_mask) != 0) ? 1 : 0;
            total_points += (int)ach->points;
            if (is_unlocked) {
                unlocked_count++;
                earned_points += (int)ach->points;
            }

            if (out_list && populated < max_count) {
                pspra_achievement_info_t* dst = &out_list[populated];
                dst->id = (unsigned)ach->id;
                snprintf(dst->title, sizeof(dst->title), "%s",
                         ach->title ? ach->title : "");
                snprintf(dst->description, sizeof(dst->description), "%s",
                         ach->description ? ach->description : "");
                dst->points = (unsigned)ach->points;
                dst->unlocked = is_unlocked;
                dst->is_missable =
                    (ach->type == RC_CLIENT_ACHIEVEMENT_TYPE_MISSABLE) ? 1 : 0;
                populated++;
            }
        }
    }

    rc_client_destroy_achievement_list(list);

    if (out_unlocked_count) *out_unlocked_count = unlocked_count;
    if (out_total_points) *out_total_points = total_points;
    if (out_earned_points) *out_earned_points = earned_points;

    return populated;
}

const char* pspra_get_game_title(void) {
    if (!g_client) {
        return NULL;
    }
    const rc_client_game_t* game = rc_client_get_game_info(g_client);
    if (!game || game->id == 0 || !game->title || game->title[0] == '\0') {
        return NULL;
    }
    return game->title;
}

int pspra_is_hardcore_enabled(void) {
    return 0;
}

void pspra_reset(void) {
    if (g_client) {
        rc_client_reset(g_client);
    }
}
