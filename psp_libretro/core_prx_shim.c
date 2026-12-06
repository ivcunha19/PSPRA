#include <pspkernel.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>

#include "pspra_core_api.h"

#if defined(CORE_GPSP)
PSP_MODULE_INFO("PSPRA_Core_GBA", 0, 1, 0);
#else
PSP_MODULE_INFO("PSPRA_Core_SNES", 0, 1, 0);
#endif

static const pspra_core_host_t *g_host = NULL;
static uint32_t g_host_gp = 0;
static uint32_t g_core_gp = 0;

static retro_environment_t        g_host_env_cb = NULL;
static retro_video_refresh_t      g_host_video_cb = NULL;
static retro_audio_sample_t       g_host_audio_cb = NULL;
static retro_audio_sample_batch_t g_host_audio_batch_cb = NULL;
static retro_input_poll_t         g_host_input_poll_cb = NULL;
static retro_input_state_t        g_host_input_state_cb = NULL;

__attribute__((noinline))
static uint32_t gp_get_and_set(uint32_t new_gp) {
    uint32_t old_gp;
    __asm__ volatile (
        "move %0, $28\n\t"
        "move $28, %1\n\t"
        : "=&r"(old_gp)
        : "r"(new_gp)
        : "memory"
    );
    return old_gp;
}

__attribute__((noinline))
static void gp_set(uint32_t gp) {
    __asm__ volatile (
        "move $28, %0\n\t"
        :
        : "r"(gp)
        : "memory"
    );
}

__attribute__((noinline))
static uint32_t gp_read(void) {
    uint32_t gp;
    __asm__ volatile (
        "move %0, $28\n\t"
        : "=r"(gp)
    );
    return gp;
}

static bool prx_env_cb(unsigned cmd, void *data) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    bool ret = g_host_env_cb(cmd, data);
    gp_set(saved);
    return ret;
}

static void prx_video_cb(const void *data, unsigned width, unsigned height, size_t pitch) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    g_host_video_cb(data, width, height, pitch);
    gp_set(saved);
}

static void prx_audio_cb(int16_t left, int16_t right) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    g_host_audio_cb(left, right);
    gp_set(saved);
}

static size_t prx_audio_batch_cb(const int16_t *data, size_t frames) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    size_t ret = g_host_audio_batch_cb(data, frames);
    gp_set(saved);
    return ret;
}

static void prx_input_poll_cb(void) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    g_host_input_poll_cb();
    gp_set(saved);
}

static int16_t prx_input_state_cb(unsigned port, unsigned device, unsigned index, unsigned id) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int16_t ret = g_host_input_state_cb(port, device, index, id);
    gp_set(saved);
    return ret;
}

static void prx_retro_init(void) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    retro_init();
    gp_set(saved);
}

static void prx_retro_deinit(void) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    retro_deinit();
    gp_set(saved);
}

static unsigned prx_retro_api_version(void) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    unsigned ret = retro_api_version();
    gp_set(saved);
    return ret;
}

static void prx_retro_get_system_info(struct retro_system_info *info) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    retro_get_system_info(info);
    gp_set(saved);
}

static void prx_retro_get_system_av_info(struct retro_system_av_info *info) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    retro_get_system_av_info(info);
    gp_set(saved);
}

static void prx_retro_set_environment(retro_environment_t cb) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    g_host_env_cb = cb;
    retro_set_environment(cb ? prx_env_cb : NULL);
    gp_set(saved);
}

static void prx_retro_set_video_refresh(retro_video_refresh_t cb) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    g_host_video_cb = cb;
    retro_set_video_refresh(cb ? prx_video_cb : NULL);
    gp_set(saved);
}

static void prx_retro_set_audio_sample(retro_audio_sample_t cb) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    g_host_audio_cb = cb;
    retro_set_audio_sample(cb ? prx_audio_cb : NULL);
    gp_set(saved);
}

static void prx_retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    g_host_audio_batch_cb = cb;
    retro_set_audio_sample_batch(cb ? prx_audio_batch_cb : NULL);
    gp_set(saved);
}

static void prx_retro_set_input_poll(retro_input_poll_t cb) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    g_host_input_poll_cb = cb;
    retro_set_input_poll(cb ? prx_input_poll_cb : NULL);
    gp_set(saved);
}

static void prx_retro_set_input_state(retro_input_state_t cb) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    g_host_input_state_cb = cb;
    retro_set_input_state(cb ? prx_input_state_cb : NULL);
    gp_set(saved);
}

static void prx_retro_set_controller_port_device(unsigned port, unsigned device) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    retro_set_controller_port_device(port, device);
    gp_set(saved);
}

static void prx_retro_reset(void) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    retro_reset();
    gp_set(saved);
}

static void prx_retro_run(void) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    retro_run();
    gp_set(saved);
}

static bool prx_retro_load_game(const struct retro_game_info *game) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    bool ret = retro_load_game(game);
    gp_set(saved);
    return ret;
}

static void prx_retro_unload_game(void) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    retro_unload_game();
    gp_set(saved);
}

static void *prx_retro_get_memory_data(unsigned id) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    void *ret = retro_get_memory_data(id);
    gp_set(saved);
    return ret;
}

static size_t prx_retro_get_memory_size(unsigned id) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    size_t ret = retro_get_memory_size(id);
    gp_set(saved);
    return ret;
}

static size_t prx_retro_serialize_size(void) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    size_t ret = retro_serialize_size();
    gp_set(saved);
    return ret;
}

static bool prx_retro_serialize(void *data, size_t size) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    bool ret = retro_serialize(data, size);
    gp_set(saved);
    return ret;
}

static bool prx_retro_unserialize(const void *data, size_t size) {
    uint32_t saved = gp_get_and_set(g_core_gp);
    bool ret = retro_unserialize(data, size);
    gp_set(saved);
    return ret;
}

int module_start(SceSize args, void *argp) {
    if (args < sizeof(void *) || argp == NULL) {
        return -1;
    }

    pspra_core_init_args_t *init = *(pspra_core_init_args_t * const *)argp;
    if (!init || !init->host || !init->out_api) {
        return -1;
    }

    g_host = init->host;
    g_host_gp = init->host_gp;
    g_core_gp = gp_read();

    pspra_core_api_t *api = init->out_api;
    api->magic                            = PSPRA_CORE_API_MAGIC;
    api->api_version                      = PSPRA_CORE_API_VERSION;
    api->retro_init                       = prx_retro_init;
    api->retro_deinit                     = prx_retro_deinit;
    api->retro_api_version                = prx_retro_api_version;
    api->retro_get_system_info            = prx_retro_get_system_info;
    api->retro_get_system_av_info         = prx_retro_get_system_av_info;
    api->retro_set_environment            = prx_retro_set_environment;
    api->retro_set_video_refresh          = prx_retro_set_video_refresh;
    api->retro_set_audio_sample           = prx_retro_set_audio_sample;
    api->retro_set_audio_sample_batch     = prx_retro_set_audio_sample_batch;
    api->retro_set_input_poll             = prx_retro_set_input_poll;
    api->retro_set_input_state            = prx_retro_set_input_state;
    api->retro_set_controller_port_device = prx_retro_set_controller_port_device;
    api->retro_reset                      = prx_retro_reset;
    api->retro_run                        = prx_retro_run;
    api->retro_load_game                  = prx_retro_load_game;
    api->retro_unload_game                = prx_retro_unload_game;
    api->retro_get_memory_data            = prx_retro_get_memory_data;
    api->retro_get_memory_size            = prx_retro_get_memory_size;
    api->retro_serialize_size             = prx_retro_serialize_size;
    api->retro_serialize                  = prx_retro_serialize;
    api->retro_unserialize                = prx_retro_unserialize;
    return 0;
}

int module_stop(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    g_host = NULL;
    return 0;
}

void *__wrap_malloc(size_t size) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    void *ret = g_host->malloc_fn(size);
    gp_set(saved);
    return ret;
}

void *__wrap_calloc(size_t nmemb, size_t size) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    void *ret = g_host->calloc_fn(nmemb, size);
    gp_set(saved);
    return ret;
}

void *__wrap_realloc(void *ptr, size_t size) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    void *ret = g_host->realloc_fn(ptr, size);
    gp_set(saved);
    return ret;
}

void __wrap_free(void *ptr) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    g_host->free_fn(ptr);
    gp_set(saved);
}

char *__wrap_strdup(const char *s) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    char *ret = g_host->strdup_fn(s);
    gp_set(saved);
    return ret;
}

void __wrap_abort(void) {
    gp_set(g_host_gp);
    g_host->abort_fn();
    while (1) {
        sceKernelDelayThread(1000000);
    }
}

FILE *__wrap_fopen(const char *path, const char *mode) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    FILE *ret = g_host->fopen_fn(path, mode);
    gp_set(saved);
    return ret;
}

int __wrap_fclose(FILE *stream) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->fclose_fn(stream);
    gp_set(saved);
    return ret;
}

size_t __wrap_fread(void *ptr, size_t size, size_t nmemb, FILE *stream) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    size_t ret = g_host->fread_fn(ptr, size, nmemb, stream);
    gp_set(saved);
    return ret;
}

size_t __wrap_fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    size_t ret = g_host->fwrite_fn(ptr, size, nmemb, stream);
    gp_set(saved);
    return ret;
}

int __wrap_fseek(FILE *stream, long offset, int whence) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->fseek_fn(stream, offset, whence);
    gp_set(saved);
    return ret;
}

long __wrap_ftell(FILE *stream) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    long ret = g_host->ftell_fn(stream);
    gp_set(saved);
    return ret;
}

int __wrap_fseeko(FILE *stream, off_t offset, int whence) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->fseeko_fn(stream, offset, whence);
    gp_set(saved);
    return ret;
}

off_t __wrap_ftello(FILE *stream) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    off_t ret = g_host->ftello_fn(stream);
    gp_set(saved);
    return ret;
}

int __wrap_fflush(FILE *stream) {
    (void)stream;
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->fflush_fn(NULL);
    gp_set(saved);
    return ret;
}

int __wrap_open(const char *pathname, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->open_fn(pathname, flags, mode);
    gp_set(saved);
    return ret;
}

ssize_t __wrap_read(int fd, void *buf, size_t count) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    ssize_t ret = g_host->read_fn(fd, buf, count);
    gp_set(saved);
    return ret;
}

ssize_t __wrap_write(int fd, const void *buf, size_t count) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    ssize_t ret = g_host->write_fn(fd, buf, count);
    gp_set(saved);
    return ret;
}

int __wrap_close(int fd) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->close_fn(fd);
    gp_set(saved);
    return ret;
}

off_t __wrap_lseek(int fd, off_t offset, int whence) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    off_t ret = g_host->lseek_fn(fd, offset, whence);
    gp_set(saved);
    return ret;
}

int __wrap_stat(const char *pathname, struct stat *statbuf) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->stat_fn(pathname, statbuf);
    gp_set(saved);
    return ret;
}

int __wrap_remove(const char *pathname) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->remove_fn(pathname);
    gp_set(saved);
    return ret;
}

int __wrap_rename(const char *oldpath, const char *newpath) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->rename_fn(oldpath, newpath);
    gp_set(saved);
    return ret;
}

int __wrap_mkdir(const char *pathname, mode_t mode) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->mkdir_fn(pathname, mode);
    gp_set(saved);
    return ret;
}

DIR *__wrap_opendir(const char *name) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    DIR *ret = g_host->opendir_fn(name);
    gp_set(saved);
    return ret;
}

struct dirent *__wrap_readdir(DIR *dirp) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    struct dirent *ret = g_host->readdir_fn(dirp);
    gp_set(saved);
    return ret;
}

int __wrap_closedir(DIR *dirp) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->closedir_fn(dirp);
    gp_set(saved);
    return ret;
}

int __wrap_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->vprintf_fn(fmt, ap);
    gp_set(saved);
    va_end(ap);
    return ret;
}

int __wrap_vsnprintf(char *str, size_t size, const char *fmt, va_list ap) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->vsnprintf_fn(str, size, fmt, ap);
    gp_set(saved);
    return ret;
}

int __wrap_snprintf(char *str, size_t size, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->vsnprintf_fn(str, size, fmt, ap);
    gp_set(saved);
    va_end(ap);
    return ret;
}

int __wrap_sprintf(char *str, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->vsprintf_fn(str, fmt, ap);
    gp_set(saved);
    va_end(ap);
    return ret;
}

int __wrap_sscanf(const char *str, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->vsscanf_fn(str, fmt, ap);
    gp_set(saved);
    va_end(ap);
    return ret;
}

time_t __wrap_time(time_t *tloc) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    time_t ret = g_host->time_fn(tloc);
    gp_set(saved);
    return ret;
}

struct tm *__wrap_localtime(const time_t *timep) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    struct tm *ret = g_host->localtime_fn(timep);
    gp_set(saved);
    return ret;
}

size_t __wrap_strftime(char *s, size_t max, const char *format, const struct tm *tm) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    size_t ret = g_host->strftime_fn(s, max, format, tm);
    gp_set(saved);
    return ret;
}

size_t __wrap_mbstowcs(wchar_t *dest, const char *src, size_t n) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    size_t ret = g_host->mbstowcs_fn(dest, src, n);
    gp_set(saved);
    return ret;
}

size_t __wrap_wcstombs(char *dest, const wchar_t *src, size_t n) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    size_t ret = g_host->wcstombs_fn(dest, src, n);
    gp_set(saved);
    return ret;
}

int __wrap_rand(void) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->rand_fn();
    gp_set(saved);
    return ret;
}

void __wrap_srand(unsigned int seed) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    g_host->srand_fn(seed);
    gp_set(saved);
}

int __wrap_atoi(const char *nptr) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    int ret = g_host->atoi_fn(nptr);
    gp_set(saved);
    return ret;
}

long __wrap_strtol(const char *nptr, char **endptr, int base) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    long ret = g_host->strtol_fn(nptr, endptr, base);
    gp_set(saved);
    return ret;
}

unsigned long __wrap_strtoul(const char *nptr, char **endptr, int base) {
    uint32_t saved = gp_get_and_set(g_host_gp);
    unsigned long ret = g_host->strtoul_fn(nptr, endptr, base);
    gp_set(saved);
    return ret;
}
