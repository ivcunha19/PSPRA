#ifndef PSPRA_CORE_API_H
#define PSPRA_CORE_API_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <libretro.h>

#define PSPRA_CORE_API_MAGIC   0x50535043u /* 'PSPC' */
#define PSPRA_CORE_API_VERSION 2u

typedef struct {
    void *(*malloc_fn)(size_t size);
    void *(*calloc_fn)(size_t nmemb, size_t size);
    void *(*realloc_fn)(void *ptr, size_t size);
    void  (*free_fn)(void *ptr);
    char *(*strdup_fn)(const char *s);
    void  (*abort_fn)(void);

    FILE *(*fopen_fn)(const char *path, const char *mode);
    int   (*fclose_fn)(FILE *stream);
    size_t (*fread_fn)(void *ptr, size_t size, size_t nmemb, FILE *stream);
    size_t (*fwrite_fn)(const void *ptr, size_t size, size_t nmemb, FILE *stream);
    int   (*fseek_fn)(FILE *stream, long offset, int whence);
    long  (*ftell_fn)(FILE *stream);
    int   (*fseeko_fn)(FILE *stream, off_t offset, int whence);
    off_t (*ftello_fn)(FILE *stream);
    int   (*fflush_fn)(FILE *stream);

    int     (*open_fn)(const char *pathname, int flags, mode_t mode);
    ssize_t (*read_fn)(int fd, void *buf, size_t count);
    ssize_t (*write_fn)(int fd, const void *buf, size_t count);
    int     (*close_fn)(int fd);
    off_t   (*lseek_fn)(int fd, off_t offset, int whence);
    int     (*stat_fn)(const char *pathname, struct stat *statbuf);
    int     (*remove_fn)(const char *pathname);
    int     (*rename_fn)(const char *oldpath, const char *newpath);
    int     (*mkdir_fn)(const char *pathname, mode_t mode);
    DIR    *(*opendir_fn)(const char *name);
    struct dirent *(*readdir_fn)(DIR *dirp);
    int     (*closedir_fn)(DIR *dirp);

    int (*vprintf_fn)(const char *fmt, va_list ap);
    int (*vsnprintf_fn)(char *str, size_t size, const char *fmt, va_list ap);
    int (*vsprintf_fn)(char *str, const char *fmt, va_list ap);
    int (*vsscanf_fn)(const char *str, const char *fmt, va_list ap);

    time_t (*time_fn)(time_t *tloc);
    struct tm *(*localtime_fn)(const time_t *timep);
    size_t (*strftime_fn)(char *s, size_t max, const char *format, const struct tm *tm);
    size_t (*mbstowcs_fn)(wchar_t *dest, const char *src, size_t n);
    size_t (*wcstombs_fn)(char *dest, const wchar_t *src, size_t n);

    int  (*rand_fn)(void);
    void (*srand_fn)(unsigned int seed);
    int  (*atoi_fn)(const char *nptr);
    long (*strtol_fn)(const char *nptr, char **endptr, int base);
    unsigned long (*strtoul_fn)(const char *nptr, char **endptr, int base);
} pspra_core_host_t;

typedef struct {
    uint32_t magic;
    uint32_t api_version;

    void (*retro_init)(void);
    void (*retro_deinit)(void);
    unsigned (*retro_api_version)(void);
    void (*retro_get_system_info)(struct retro_system_info *info);
    void (*retro_get_system_av_info)(struct retro_system_av_info *info);
    void (*retro_set_environment)(retro_environment_t cb);
    void (*retro_set_video_refresh)(retro_video_refresh_t cb);
    void (*retro_set_audio_sample)(retro_audio_sample_t cb);
    void (*retro_set_audio_sample_batch)(retro_audio_sample_batch_t cb);
    void (*retro_set_input_poll)(retro_input_poll_t cb);
    void (*retro_set_input_state)(retro_input_state_t cb);
    void (*retro_set_controller_port_device)(unsigned port, unsigned device);
    void (*retro_reset)(void);
    void (*retro_run)(void);
    bool (*retro_load_game)(const struct retro_game_info *game);
    void (*retro_unload_game)(void);
    void *(*retro_get_memory_data)(unsigned id);
    size_t (*retro_get_memory_size)(unsigned id);
    size_t (*retro_serialize_size)(void);
    bool (*retro_serialize)(void *data, size_t size);
    bool (*retro_unserialize)(const void *data, size_t size);
} pspra_core_api_t;

typedef struct {
    const pspra_core_host_t *host;
    pspra_core_api_t *out_api;
    uint32_t host_gp;
} pspra_core_init_args_t;

#endif
