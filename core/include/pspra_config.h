#ifndef PSPRA_CONFIG_H
#define PSPRA_CONFIG_H

#ifdef __cplusplus
extern "C" {
#endif

/* Portable PSP physical button identifiers for button-by-button remapping */
enum {
    PSPRA_BTN_CROSS    = 0,
    PSPRA_BTN_CIRCLE   = 1,
    PSPRA_BTN_SQUARE   = 2,
    PSPRA_BTN_TRIANGLE = 3,
    PSPRA_BTN_L        = 4,
    PSPRA_BTN_R        = 5,
    PSPRA_BTN_START    = 6,
    PSPRA_BTN_SELECT   = 7,
    PSPRA_BTN_COUNT    = 8
};

/* Logical core button indices (matches retro joypad buttons) */
enum {
    PSPRA_MAP_B      = 0,
    PSPRA_MAP_A      = 1,
    PSPRA_MAP_Y      = 2,
    PSPRA_MAP_X      = 3,
    PSPRA_MAP_L      = 4,
    PSPRA_MAP_R      = 5,
    PSPRA_MAP_START  = 6,
    PSPRA_MAP_SELECT = 7,
    PSPRA_MAP_COUNT  = 8
};

typedef struct {
    char username[64];
    char password[64]; // Supports password or API/Connect token
    char proxy_ip[64];
    int proxy_port;
    int use_proxy;     // 0 = Direct HTTPS (TLS 1.2) [default], 1 = HTTP Proxy fallback
    int wifi_profile;  // 1-based PSP Netconf utility profile index (default: 1)
    int hardcore_mode; // 0 = Softcore (default), 1 = Hardcore
    int video_scale;   // 0 = 1:1, 1 = 4:3, 2 = Fullscreen (default: 1)
    int video_filter;  // 0 = Nearest/Sharp, 1 = Bilinear/Smooth (default: 1)
    int show_fps;      // 0 = Off, 1 = On (default: 0)
    int button_layout; // Legacy fallback (0 = Standard, 1 = Ergonomic/GBA)
    int button_map[PSPRA_MAP_COUNT]; // Maps PSPRA_MAP_* -> PSPRA_BTN_*
} pspra_config_t;

/**
 * Returns a pointer to the global singleton configuration struct.
 */
const pspra_config_t* pspra_config_get(void);

/**
 * Loads configuration from custom_path (if non-NULL) or "config.ini" relative
 * to the EBOOT.PBP working directory.
 *
 * Returns 1 if a configuration file was loaded with valid credentials,
 * or 0 if no file was found or credentials are missing/placeholders.
 */
int pspra_config_load(const char* custom_path);

/**
 * Creates a template config.ini file at the given path with placeholder values.
 * Returns 1 on success, 0 on failure.
 */
int pspra_config_create_template(const char* path);

/**
 * Returns 1 if the current configuration has non-empty, non-placeholder credentials.
 */
int pspra_config_has_valid_credentials(void);

/**
 * Returns 1 if HTTP proxy mode is active (use_proxy == 1 and proxy_ip is non-empty).
 */
int pspra_config_is_proxy_active(void);

/**
 * Sets whether to use HTTP proxy mode (1) or Direct HTTPS mode (0).
 */
void pspra_config_set_use_proxy(int enabled);

/**
 * Updates video display preferences (scale, filter, FPS overlay).
 */
void pspra_config_set_video(int video_scale, int video_filter, int show_fps);

/**
 * Updates the default PSP Wi-Fi profile index (1..20).
 */
void pspra_config_set_wifi_profile(int profile_id);

/**
 * Updates RetroAchievements account credentials in memory.
 */
void pspra_config_set_credentials(const char* username, const char* password);

/**
 * Updates Hardcore mode preference (0 = Softcore, 1 = Hardcore).
 */
void pspra_config_set_hardcore_mode(int enabled);

/**
 * Updates the legacy button layout preference (0 = Standard, 1 = Ergonomic/GBA).
 */
void pspra_config_set_button_layout(int button_layout);

/**
 * Updates a single button mapping entry (PSPRA_MAP_* -> PSPRA_BTN_*).
 */
void pspra_config_set_button_map(int map_idx, int psp_btn);

/**
 * Resets all button mappings to standard PSP defaults.
 */
void pspra_config_reset_button_map(void);

/**
 * Saves configuration to path (defaults to "config.ini" if NULL/empty).
 * If cfg is non-NULL, updates the active in-memory configuration and writes it;
 * if cfg is NULL, writes the current in-memory configuration.
 * Returns 1 on success, 0 on failure.
 */
int pspra_config_save(const char* path, const pspra_config_t* cfg);

#ifdef __cplusplus
}
#endif

#endif // PSPRA_CONFIG_H
