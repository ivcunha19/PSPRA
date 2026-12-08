#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __PSP__
#include <pspkernel.h>
#include <pspdebug.h>
#define PSPRA_LOG(...) pspDebugScreenPrintf(__VA_ARGS__)
#else
#define PSPRA_LOG(...) printf(__VA_ARGS__)
#endif

#include "pspra_config.h"

static pspra_config_t g_config = {
    .username      = "",
    .password      = "",
    .proxy_ip      = "",
    .proxy_port    = 8080,
    .use_proxy     = 0,
    .wifi_profile  = 1,
    .hardcore_mode = 0,
    .video_scale   = 1,
    .video_filter  = 1,
    .show_fps      = 0,
    .button_layout = 0,
    .button_map    = {
        PSPRA_BTN_CROSS,    /* B */
        PSPRA_BTN_CIRCLE,   /* A */
        PSPRA_BTN_SQUARE,   /* Y */
        PSPRA_BTN_TRIANGLE, /* X */
        PSPRA_BTN_L,        /* L */
        PSPRA_BTN_R,        /* R */
        PSPRA_BTN_START,    /* START */
        PSPRA_BTN_SELECT    /* SELECT */
    }
};

static char g_loaded_config_path[256] = "config.ini";

static const char* psp_btn_to_key_str(int btn) {
    switch (btn) {
        case PSPRA_BTN_CROSS:    return "cross";
        case PSPRA_BTN_CIRCLE:   return "circle";
        case PSPRA_BTN_SQUARE:   return "square";
        case PSPRA_BTN_TRIANGLE: return "triangle";
        case PSPRA_BTN_L:        return "l";
        case PSPRA_BTN_R:        return "r";
        case PSPRA_BTN_START:    return "start";
        case PSPRA_BTN_SELECT:   return "select";
        default:                 return "cross";
    }
}

static int parse_psp_btn_str(const char* val) {
    if (!val || val[0] == '\0') return -1;
    if (strcmp(val, "cross") == 0    || strcmp(val, "x") == 0)  return PSPRA_BTN_CROSS;
    if (strcmp(val, "circle") == 0   || strcmp(val, "o") == 0)  return PSPRA_BTN_CIRCLE;
    if (strcmp(val, "square") == 0   || strcmp(val, "sq") == 0) return PSPRA_BTN_SQUARE;
    if (strcmp(val, "triangle") == 0 || strcmp(val, "tr") == 0) return PSPRA_BTN_TRIANGLE;
    if (strcmp(val, "l") == 0        || strcmp(val, "l1") == 0) return PSPRA_BTN_L;
    if (strcmp(val, "r") == 0        || strcmp(val, "r1") == 0) return PSPRA_BTN_R;
    if (strcmp(val, "start") == 0)                              return PSPRA_BTN_START;
    if (strcmp(val, "select") == 0)                             return PSPRA_BTN_SELECT;
    return -1;
}

static char* trim_whitespace(char* str) {
    if (!str) {
        return str;
    }

    while (*str == ' ' || *str == '\t' || *str == '\r' || *str == '\n') {
        str++;
    }

    if (*str == '\0') {
        return str;
    }

    char* end = str + strlen(str) - 1;
    while (end > str && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')) {
        *end = '\0';
        end--;
    }

    // Strip optional matching quotes around value
    size_t len = strlen(str);
    if (len >= 2 && ((str[0] == '"' && str[len - 1] == '"') ||
                     (str[0] == '\'' && str[len - 1] == '\''))) {
        str[len - 1] = '\0';
        str++;
    }

    return str;
}

static int is_placeholder_or_empty(const char* str) {
    if (!str || str[0] == '\0') {
        return 1;
    }
    if (strcmp(str, "YOUR_USERNAME") == 0 ||
        strcmp(str, "YOUR_PASSWORD") == 0 ||
        strcmp(str, "YOUR_RA_USERNAME") == 0 ||
        strcmp(str, "YOUR_RA_PASSWORD") == 0) {
        return 1;
    }
    return 0;
}

const pspra_config_t* pspra_config_get(void) {
    return &g_config;
}

int pspra_config_has_valid_credentials(void) {
    return (!is_placeholder_or_empty(g_config.username) &&
            !is_placeholder_or_empty(g_config.password));
}

int pspra_config_is_proxy_active(void) {
    return (g_config.use_proxy != 0 && g_config.proxy_ip[0] != '\0') ? 1 : 0;
}

void pspra_config_set_use_proxy(int enabled) {
    g_config.use_proxy = enabled ? 1 : 0;
}

void pspra_config_set_video(int video_scale, int video_filter, int show_fps) {
    if (video_scale >= 0 && video_scale <= 2) {
        g_config.video_scale = video_scale;
    }
    g_config.video_filter = video_filter ? 1 : 0;
    g_config.show_fps = show_fps ? 1 : 0;
}

void pspra_config_set_wifi_profile(int profile_id) {
    if (profile_id >= 1 && profile_id <= 20) {
        g_config.wifi_profile = profile_id;
    }
}

void pspra_config_set_credentials(const char* username, const char* password) {
    if (username) {
        strncpy(g_config.username, username, sizeof(g_config.username) - 1);
        g_config.username[sizeof(g_config.username) - 1] = '\0';
    }
    if (password) {
        strncpy(g_config.password, password, sizeof(g_config.password) - 1);
        g_config.password[sizeof(g_config.password) - 1] = '\0';
    }
}

void pspra_config_set_hardcore_mode(int enabled) {
    g_config.hardcore_mode = enabled ? 1 : 0;
}

void pspra_config_set_button_layout(int button_layout) {
    g_config.button_layout = button_layout ? 1 : 0;
}

void pspra_config_set_button_map(int map_idx, int psp_btn) {
    if (map_idx >= 0 && map_idx < PSPRA_MAP_COUNT &&
        psp_btn >= 0 && psp_btn < PSPRA_BTN_COUNT) {
        g_config.button_map[map_idx] = psp_btn;
    }
}

void pspra_config_reset_button_map(void) {
    g_config.button_map[PSPRA_MAP_B]      = PSPRA_BTN_CROSS;
    g_config.button_map[PSPRA_MAP_A]      = PSPRA_BTN_CIRCLE;
    g_config.button_map[PSPRA_MAP_Y]      = PSPRA_BTN_SQUARE;
    g_config.button_map[PSPRA_MAP_X]      = PSPRA_BTN_TRIANGLE;
    g_config.button_map[PSPRA_MAP_L]      = PSPRA_BTN_L;
    g_config.button_map[PSPRA_MAP_R]      = PSPRA_BTN_R;
    g_config.button_map[PSPRA_MAP_START]  = PSPRA_BTN_START;
    g_config.button_map[PSPRA_MAP_SELECT] = PSPRA_BTN_SELECT;
    g_config.button_layout = 0;
}

int pspra_config_save(const char* path, const pspra_config_t* cfg) {
    const char* target_path = "config.ini";
    if (path && path[0] != '\0') {
        target_path = path;
    } else if (g_loaded_config_path[0] != '\0') {
        target_path = g_loaded_config_path;
    }

    if (cfg != NULL && cfg != &g_config) {
        g_config = *cfg;
    }

    FILE* fp = fopen(target_path, "w");
    if (!fp) {
        PSPRA_LOG("[Config] Error: Failed to save %s.\n", target_path);
        return 0;
    }

    strncpy(g_loaded_config_path, target_path, sizeof(g_loaded_config_path) - 1);
    g_loaded_config_path[sizeof(g_loaded_config_path) - 1] = '\0';

    fprintf(fp, "# ZenithPSP Runtime Configuration\n");
    fprintf(fp, "[retroachievements]\n");
    fprintf(fp, "username = %s\n", g_config.username);
    fprintf(fp, "password = %s\n", g_config.password);
    fprintf(fp, "hardcore_mode = %d\n\n", g_config.hardcore_mode ? 1 : 0);
    fprintf(fp, "[network]\n");
    fprintf(fp, "# use_proxy = 0 uses Direct HTTPS (TLS 1.2); use_proxy = 1 uses HTTP proxy.py\n");
    fprintf(fp, "use_proxy = %d\n", g_config.use_proxy ? 1 : 0);
    fprintf(fp, "proxy_ip = %s\n", g_config.proxy_ip);
    fprintf(fp, "proxy_port = %d\n", g_config.proxy_port);
    fprintf(fp, "wifi_profile = %d\n\n", g_config.wifi_profile);
    fprintf(fp, "[video]\n");
    fprintf(fp, "video_scale = %d\n", g_config.video_scale);
    fprintf(fp, "video_filter = %d\n", g_config.video_filter);
    fprintf(fp, "show_fps = %d\n\n", g_config.show_fps);
    fprintf(fp, "[controls]\n");
    fprintf(fp, "button_layout = %d\n", g_config.button_layout ? 1 : 0);
    fprintf(fp, "btn_b = %s\n", psp_btn_to_key_str(g_config.button_map[PSPRA_MAP_B]));
    fprintf(fp, "btn_a = %s\n", psp_btn_to_key_str(g_config.button_map[PSPRA_MAP_A]));
    fprintf(fp, "btn_y = %s\n", psp_btn_to_key_str(g_config.button_map[PSPRA_MAP_Y]));
    fprintf(fp, "btn_x = %s\n", psp_btn_to_key_str(g_config.button_map[PSPRA_MAP_X]));
    fprintf(fp, "btn_l = %s\n", psp_btn_to_key_str(g_config.button_map[PSPRA_MAP_L]));
    fprintf(fp, "btn_r = %s\n", psp_btn_to_key_str(g_config.button_map[PSPRA_MAP_R]));
    fprintf(fp, "btn_start = %s\n", psp_btn_to_key_str(g_config.button_map[PSPRA_MAP_START]));
    fprintf(fp, "btn_select = %s\n", psp_btn_to_key_str(g_config.button_map[PSPRA_MAP_SELECT]));
    fclose(fp);
    return 1;
}

int pspra_config_create_template(const char* path) {
    const char* target_path = (path && path[0] != '\0') ? path : "config.ini";

    FILE* fp = fopen(target_path, "w");
    if (!fp) {
        PSPRA_LOG("[Config] Error: Failed to create template %s.\n", target_path);
        return 0;
    }

    fprintf(fp, "# ZenithPSP Runtime Configuration\n");
    fprintf(fp, "[retroachievements]\n");
    fprintf(fp, "username = YOUR_USERNAME\n");
    fprintf(fp, "password = YOUR_PASSWORD\n");
    fprintf(fp, "hardcore_mode = 0\n\n");
    fprintf(fp, "[network]\n");
    fprintf(fp, "# use_proxy = 0 uses Direct HTTPS (TLS 1.2); use_proxy = 1 uses HTTP proxy.py\n");
    fprintf(fp, "use_proxy = 0\n");
    fprintf(fp, "proxy_ip =\n");
    fprintf(fp, "proxy_port = 8080\n");
    fprintf(fp, "wifi_profile = 1\n\n");
    fprintf(fp, "[video]\n");
    fprintf(fp, "video_scale = 1\n");
    fprintf(fp, "video_filter = 1\n");
    fprintf(fp, "show_fps = 0\n\n");
    fprintf(fp, "[controls]\n");
    fprintf(fp, "button_layout = 0\n");
    fclose(fp);

    PSPRA_LOG("[Config] Created template config.ini. Please edit it with your RetroAchievements credentials.\n");
    return 1;
}

int pspra_config_load(const char* custom_path) {
    // Reset to safe defaults before parsing
    g_config.username[0] = '\0';
    g_config.password[0] = '\0';
    g_config.proxy_ip[0] = '\0';
    g_config.proxy_port    = 8080;
    g_config.use_proxy     = 0;
    g_config.wifi_profile  = 1;
    g_config.hardcore_mode = 0;
    g_config.video_scale   = 1;
    g_config.video_filter  = 1;
    g_config.show_fps      = 0;
    pspra_config_reset_button_map();

    const char* target_path = (custom_path != NULL && custom_path[0] != '\0')
                                  ? custom_path
                                  : "config.ini";

#ifdef __PSP__
    SceUID check_fd = sceIoOpen(target_path, PSP_O_RDONLY, 0);
    if (check_fd < 0) {
        if (pspra_config_save(target_path, &g_config)) {
            PSPRA_LOG("[Config] Created default %s on first startup.\n", target_path);
        }
        return 0;
    }
    sceIoClose(check_fd);
#endif

    FILE* fp = fopen(target_path, "r");
    if (!fp) {
        if (pspra_config_save(target_path, &g_config)) {
            PSPRA_LOG("[Config] Created default %s on first startup.\n", target_path);
        }
        return 0;
    }

    const char* loaded_path = target_path;

    strncpy(g_loaded_config_path, loaded_path, sizeof(g_loaded_config_path) - 1);
    g_loaded_config_path[sizeof(g_loaded_config_path) - 1] = '\0';

    int saw_use_proxy = 0;
    int saw_custom_map = 0;
    char line[256];
    while (fgets(line, sizeof(line), fp) != NULL) {
        // Strip inline comments (# or ;)
        for (char* p = line; *p != '\0'; p++) {
            if (*p == '#' || *p == ';') {
                *p = '\0';
                break;
            }
        }

        char* trimmed = trim_whitespace(line);
        if (trimmed[0] == '\0' || trimmed[0] == '[') {
            continue;
        }

        char* eq = strchr(trimmed, '=');
        if (!eq) {
            continue;
        }

        *eq = '\0';
        char* key = trim_whitespace(trimmed);
        char* val = trim_whitespace(eq + 1);

        if (strcmp(key, "username") == 0) {
            strncpy(g_config.username, val, sizeof(g_config.username) - 1);
            g_config.username[sizeof(g_config.username) - 1] = '\0';
        } else if (strcmp(key, "password") == 0) {
            strncpy(g_config.password, val, sizeof(g_config.password) - 1);
            g_config.password[sizeof(g_config.password) - 1] = '\0';
        } else if (strcmp(key, "use_proxy") == 0) {
            g_config.use_proxy = (atoi(val) != 0) ? 1 : 0;
            saw_use_proxy = 1;
        } else if (strcmp(key, "proxy_ip") == 0) {
            strncpy(g_config.proxy_ip, val, sizeof(g_config.proxy_ip) - 1);
            g_config.proxy_ip[sizeof(g_config.proxy_ip) - 1] = '\0';
        } else if (strcmp(key, "proxy_port") == 0) {
            int port = atoi(val);
            if (port > 0 && port <= 65535) {
                g_config.proxy_port = port;
            }
        } else if (strcmp(key, "wifi_profile") == 0) {
            int prof = atoi(val);
            if (prof >= 1 && prof <= 20) {
                g_config.wifi_profile = prof;
            }
        } else if (strcmp(key, "hardcore_mode") == 0) {
            g_config.hardcore_mode = (atoi(val) != 0) ? 1 : 0;
        } else if (strcmp(key, "video_scale") == 0) {
            int scale = atoi(val);
            if (scale >= 0 && scale <= 2) {
                g_config.video_scale = scale;
            }
        } else if (strcmp(key, "video_filter") == 0) {
            g_config.video_filter = (atoi(val) != 0) ? 1 : 0;
        } else if (strcmp(key, "show_fps") == 0) {
            g_config.show_fps = (atoi(val) != 0) ? 1 : 0;
        } else if (strcmp(key, "button_layout") == 0) {
            g_config.button_layout = (atoi(val) != 0) ? 1 : 0;
        } else if (strcmp(key, "btn_b") == 0) {
            int b = parse_psp_btn_str(val);
            if (b >= 0) { g_config.button_map[PSPRA_MAP_B] = b; saw_custom_map = 1; }
        } else if (strcmp(key, "btn_a") == 0) {
            int b = parse_psp_btn_str(val);
            if (b >= 0) { g_config.button_map[PSPRA_MAP_A] = b; saw_custom_map = 1; }
        } else if (strcmp(key, "btn_y") == 0) {
            int b = parse_psp_btn_str(val);
            if (b >= 0) { g_config.button_map[PSPRA_MAP_Y] = b; saw_custom_map = 1; }
        } else if (strcmp(key, "btn_x") == 0) {
            int b = parse_psp_btn_str(val);
            if (b >= 0) { g_config.button_map[PSPRA_MAP_X] = b; saw_custom_map = 1; }
        } else if (strcmp(key, "btn_l") == 0) {
            int b = parse_psp_btn_str(val);
            if (b >= 0) { g_config.button_map[PSPRA_MAP_L] = b; saw_custom_map = 1; }
        } else if (strcmp(key, "btn_r") == 0) {
            int b = parse_psp_btn_str(val);
            if (b >= 0) { g_config.button_map[PSPRA_MAP_R] = b; saw_custom_map = 1; }
        } else if (strcmp(key, "btn_start") == 0) {
            int b = parse_psp_btn_str(val);
            if (b >= 0) { g_config.button_map[PSPRA_MAP_START] = b; saw_custom_map = 1; }
        } else if (strcmp(key, "btn_select") == 0) {
            int b = parse_psp_btn_str(val);
            if (b >= 0) { g_config.button_map[PSPRA_MAP_SELECT] = b; saw_custom_map = 1; }
        }
    }

    fclose(fp);

    /* Legacy compatibility: apply ergonomic layout if only button_layout = 1 was set */
    if (!saw_custom_map && g_config.button_layout == 1) {
        g_config.button_map[PSPRA_MAP_B] = PSPRA_BTN_SQUARE;
        g_config.button_map[PSPRA_MAP_A] = PSPRA_BTN_CROSS;
        g_config.button_map[PSPRA_MAP_Y] = PSPRA_BTN_TRIANGLE;
        g_config.button_map[PSPRA_MAP_X] = PSPRA_BTN_CIRCLE;
    }

    /* Backward compatibility: if an older config.ini sets proxy_ip without use_proxy, enable proxy */
    if (!saw_use_proxy && g_config.proxy_ip[0] != '\0') {
        g_config.use_proxy = 1;
    }

    if (pspra_config_is_proxy_active()) {
        PSPRA_LOG("[Config] Loaded settings from %s (user: %s, mode: HTTP Proxy %s:%d)\n",
                  loaded_path,
                  (g_config.username[0] != '\0') ? g_config.username : "<empty>",
                  g_config.proxy_ip,
                  g_config.proxy_port);
    } else {
        PSPRA_LOG("[Config] Loaded settings from %s (user: %s, mode: Direct HTTPS)\n",
                  loaded_path,
                  (g_config.username[0] != '\0') ? g_config.username : "<empty>");
    }

    if (!pspra_config_has_valid_credentials()) {
        PSPRA_LOG("[Config] Warning: Username or password is missing or set to placeholder in %s.\n",
                  loaded_path);
        return 0;
    }

    return 1;
}
