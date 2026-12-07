#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

#ifdef __PSP__
#include <pspkernel.h>
#include <pspdebug.h>
#include <pspnet_inet.h>
#include <pspnet_resolver.h>
#include <psprtc.h>
#include <sys/time.h>
#else
#include <pthread.h>
#include <semaphore.h>
#include <netdb.h>
#include <time.h>
#include <sys/time.h>
#include <sys/stat.h>
#endif

#if defined(__PSP__) || defined(PSPRA_USE_BEARSSL)
#define PSPRA_HAS_BEARSSL 1
#include "bearssl.h"
#include "pspra_trust_anchors.h"
#endif

#include "pspra_config.h"
#include "pspra_client.h"
#include "pspra_net.h"

#ifdef __PSP__
#define PSPRA_LOG(...) do { if (pspra_is_logging_enabled()) pspDebugScreenPrintf(__VA_ARGS__); } while (0)
#else
#define PSPRA_LOG(...) do { if (pspra_is_logging_enabled()) printf(__VA_ARGS__); } while (0)
#endif

#define PSPRA_NET_QUEUE_SIZE 8
#define PSPRA_HTTP_MAX_RESPONSE_SIZE (2 * 1024 * 1024)
#define PSPRA_USER_AGENT "ZenithPSP/0.9.0-beta (PlayStation Portable; rcheevos)"

#define SLOT_FREE         0
#define SLOT_PENDING_IO   1
#define SLOT_COMPLETED_IO 2

typedef struct {
    char url[512];
    char* post_data;
    rc_client_server_callback_t callback;
    void* callback_data;
    char* response_body;
    size_t response_len;
    int http_status_code;
    volatile int status;
} pspra_net_slot_t;

static pspra_net_slot_t g_queue[PSPRA_NET_QUEUE_SIZE];
static volatile int g_net_running = 0;
static int g_write_idx = 0;
static int g_worker_idx = 0;
static int g_dispatch_idx = 0;

#ifdef __PSP__
static SceUID g_queue_mutex = -1;
static SceUID g_work_sema = -1;
static SceUID g_worker_thid = -1;

static void lock_queue(void) {
    if (g_queue_mutex >= 0) {
        sceKernelWaitSema(g_queue_mutex, 1, NULL);
    }
}

static void unlock_queue(void) {
    if (g_queue_mutex >= 0) {
        sceKernelSignalSema(g_queue_mutex, 1);
    }
}

static void signal_work(void) {
    if (g_work_sema >= 0) {
        sceKernelSignalSema(g_work_sema, 1);
    }
}

static void wait_work(void) {
    if (g_work_sema >= 0) {
        sceKernelWaitSema(g_work_sema, 1, NULL);
    }
}
#else
static pthread_mutex_t g_queue_mutex;
static sem_t g_work_sema;
static pthread_t g_worker_thread;

static void lock_queue(void) {
    pthread_mutex_lock(&g_queue_mutex);
}

static void unlock_queue(void) {
    pthread_mutex_unlock(&g_queue_mutex);
}

static void signal_work(void) {
    sem_post(&g_work_sema);
}

static void wait_work(void) {
    sem_wait(&g_work_sema);
}
#endif

/* ============================================================================
 * Direct HTTPS (BearSSL TLS 1.2) Implementation
 * ============================================================================ */
#ifdef PSPRA_HAS_BEARSSL

/*
 * Static BSS contexts for the single background worker thread:
 * avoids heap fragmentation and keeps stack usage minimal on PSP 1000/2000.
 * Uses half-duplex mono I/O buffer (BR_SSL_BUFSIZE_MONO ~16.7 KB) since
 * HTTP/1.1 request/response exchanges are strictly half-duplex.
 */
static br_ssl_client_context g_tls_sc;
static br_x509_minimal_context g_tls_xc;
static unsigned char g_tls_iobuf[BR_SSL_BUFSIZE_MONO];

#ifdef __PSP__
static unsigned char g_resolver_buf[1024];
#endif

/* Simple 1-entry DNS cache to avoid redundant lookups on periodic pings */
static char g_cached_host[128] = "";
static struct in_addr g_cached_addr;
static int g_cached_valid = 0;

static int parse_url(const char* url,
                     char* out_host, size_t host_cap,
                     uint16_t* out_port,
                     char* out_path, size_t path_cap) {
    const char* p = url;
    uint16_t default_port = 443;

    if (strncmp(p, "https://", 8) == 0) {
        p += 8;
        default_port = 443;
    } else if (strncmp(p, "http://", 7) == 0) {
        p += 7;
        default_port = 443; /* Always upgrade RetroAchievements direct calls to HTTPS:443 */
    }

    const char* slash = strchr(p, '/');
    const char* host_end = slash ? slash : (p + strlen(p));
    const char* colon = NULL;
    for (const char* c = p; c < host_end; c++) {
        if (*c == ':') {
            colon = c;
            break;
        }
    }

    size_t host_len = (size_t)((colon ? colon : host_end) - p);
    if (host_len == 0 || host_len >= host_cap) {
        strncpy(out_host, "retroachievements.org", host_cap - 1);
        out_host[host_cap - 1] = '\0';
    } else {
        memcpy(out_host, p, host_len);
        out_host[host_len] = '\0';
    }

    if (colon && (colon + 1) < host_end) {
        int parsed_port = atoi(colon + 1);
        *out_port = (parsed_port > 0 && parsed_port <= 65535) ? (uint16_t)parsed_port : default_port;
    } else {
        *out_port = default_port;
    }

    if (slash) {
        strncpy(out_path, slash, path_cap - 1);
        out_path[path_cap - 1] = '\0';
    } else {
        strncpy(out_path, "/", path_cap - 1);
        out_path[path_cap - 1] = '\0';
    }

    return 1;
}

static int resolve_hostname_ipv4(const char* host, struct in_addr* out_addr) {
    if (inet_pton(AF_INET, host, out_addr) == 1) {
        return 1;
    }

    if (g_cached_valid && strcmp(g_cached_host, host) == 0) {
        *out_addr = g_cached_addr;
        return 1;
    }

#ifdef __PSP__
    int rid = -1;
    int err = sceNetResolverCreate(&rid, g_resolver_buf, sizeof(g_resolver_buf));
    if (err < 0) {
        PSPRA_LOG("[PSPRA TLS] sceNetResolverCreate failed: 0x%08X\n", (unsigned int)err);
        return 0;
    }

    err = sceNetResolverStartNtoA(rid, host, out_addr, 5, 3);
    sceNetResolverDelete(rid);

    if (err < 0) {
        PSPRA_LOG("[PSPRA TLS] DNS resolution failed for %s: 0x%08X\n", host, (unsigned int)err);
        return 0;
    }
#else
    struct addrinfo hints;
    struct addrinfo* res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) {
        PSPRA_LOG("[PSPRA TLS] DNS resolution failed for %s\n", host);
        return 0;
    }

    *out_addr = ((struct sockaddr_in*)res->ai_addr)->sin_addr;
    freeaddrinfo(res);
#endif

    strncpy(g_cached_host, host, sizeof(g_cached_host) - 1);
    g_cached_host[sizeof(g_cached_host) - 1] = '\0';
    g_cached_addr = *out_addr;
    g_cached_valid = 1;
    return 1;
}

#ifdef __PSP__
/*
 * Convert civil date (year, month 1..12, day 1..31) to days since Unix Epoch (1970-01-01).
 * Avoids 32-bit time_t overflow issues.
 */
static int64_t pspra_days_from_civil(int y, unsigned m, unsigned d) {
    y -= (m <= 2);
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (m + (m > 2 ? (unsigned)-3 : 9u)) + 2u) / 5u + d - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int64_t)doe - 719468;
}
#endif

static void pspra_set_x509_current_time(br_x509_minimal_context* xc) {
    /* BearSSL epoch is January 1, 0 AD; Unix Epoch (1970-01-01) is day 719528. */
#ifdef __PSP__
    ScePspDateTime dt;
    memset(&dt, 0, sizeof(dt));
    if (sceRtcGetCurrentClock(&dt, 0) >= 0 && dt.year >= 1970 &&
        dt.month >= 1 && dt.month <= 12 && dt.day >= 1 && dt.day <= 31) {
        int64_t unix_days = pspra_days_from_civil((int)dt.year, (unsigned)dt.month, (unsigned)dt.day);
        uint32_t days = (uint32_t)(unix_days + 719528);
        uint32_t seconds = (uint32_t)dt.hour * 3600u + (uint32_t)dt.minute * 60u + (uint32_t)dt.second;
        br_x509_minimal_set_time(xc, days, seconds);
    } else {
        PSPRA_LOG("[PSPRA TLS] Warning: sceRtcGetCurrentClock(UTC) failed; certificate date check may fail.\n");
    }
#else
    time_t now = time(NULL);
    if (now > 0) {
        uint32_t days = (uint32_t)((uint64_t)now / 86400u) + 719528u;
        uint32_t seconds = (uint32_t)((uint64_t)now % 86400u);
        br_x509_minimal_set_time(xc, days, seconds);
    }
#endif
}

static void pspra_inject_tls_entropy(br_ssl_engine_context* eng) {
    unsigned char seed[32];
    static uint32_t seq = 0x13579BDFu;
    uint32_t mix = (uint32_t)(uintptr_t)&seed ^ (++seq);

#ifdef __PSP__
    for (size_t i = 0; i < sizeof(seed); i += 4) {
        uint64_t t_wide = (uint64_t)sceKernelGetSystemTimeWide();
        u64 rtc_tick = 0;
        sceRtcGetCurrentTick(&rtc_tick);
        mix ^= (uint32_t)(t_wide & 0xFFFFFFFFu);
        mix = (mix << 9) | (mix >> 23);
        mix ^= (uint32_t)(t_wide >> 32);
        mix ^= (uint32_t)(rtc_tick & 0xFFFFFFFFu);
        mix = (mix << 15) | (mix >> 17);
        mix ^= (uint32_t)(rtc_tick >> 32);
        mix += 0x9E3779B9u + (uint32_t)i;
        seed[i + 0] = (unsigned char)(mix & 0xFFu);
        seed[i + 1] = (unsigned char)((mix >> 8) & 0xFFu);
        seed[i + 2] = (unsigned char)((mix >> 16) & 0xFFu);
        seed[i + 3] = (unsigned char)((mix >> 24) & 0xFFu);
    }
#else
    struct timeval tv;
    gettimeofday(&tv, NULL);
    for (size_t i = 0; i < sizeof(seed); i += 4) {
        mix ^= (uint32_t)tv.tv_sec ^ (uint32_t)tv.tv_usec;
        mix = (mix << 11) | (mix >> 21);
        mix += 0x9E3779B9u + (uint32_t)i;
        seed[i + 0] = (unsigned char)(mix & 0xFFu);
        seed[i + 1] = (unsigned char)((mix >> 8) & 0xFFu);
        seed[i + 2] = (unsigned char)((mix >> 16) & 0xFFu);
        seed[i + 3] = (unsigned char)((mix >> 24) & 0xFFu);
    }
#endif

    br_ssl_engine_inject_entropy(eng, seed, sizeof(seed));
}

/*
 * Minimal TLS 1.2 client profile tailored for 32-bit MIPS (PSP):
 * uses compact i31/m31 asymmetric math and 32-bit constant-time symmetric engines
 * so unused BearSSL algorithms are stripped by --gc-sections.
 */
static void pspra_ssl_client_init_minimal(br_ssl_client_context* cc,
                                          br_x509_minimal_context* xc) {
    static const uint16_t suites[] = {
        BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,
        BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_CBC_SHA256,
        BR_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_256_CBC_SHA384,
        BR_TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA384
    };

    br_ssl_client_zero(cc);
    br_ssl_engine_set_versions(&cc->eng, BR_TLS12, BR_TLS12);

    br_x509_minimal_init(xc, &br_sha256_vtable, PSPRA_TAs, PSPRA_TAs_NUM);

    br_ssl_engine_set_suites(&cc->eng, suites, sizeof(suites) / sizeof(suites[0]));

    /* Compact i31/m31 asymmetric engines */
    br_ssl_client_set_rsapub(cc, &br_rsa_i31_public);
    br_ssl_engine_set_rsavrfy(&cc->eng, &br_rsa_i31_pkcs1_vrfy);
    br_ssl_engine_set_ec(&cc->eng, &br_ec_all_m31);
    br_ssl_engine_set_ecdsa(&cc->eng, &br_ecdsa_i31_vrfy_asn1);

    br_x509_minimal_set_rsa(xc, &br_rsa_i31_pkcs1_vrfy);
    br_x509_minimal_set_ecdsa(xc, &br_ec_all_m31, &br_ecdsa_i31_vrfy_asn1);

    /* Hashes for TLS 1.2 handshake and X.509 certificate chains */
    br_ssl_engine_set_hash(&cc->eng, br_sha1_ID, &br_sha1_vtable);
    br_ssl_engine_set_hash(&cc->eng, br_sha256_ID, &br_sha256_vtable);
    br_ssl_engine_set_hash(&cc->eng, br_sha384_ID, &br_sha384_vtable);
    br_ssl_engine_set_hash(&cc->eng, br_sha512_ID, &br_sha512_vtable);

    br_x509_minimal_set_hash(xc, br_sha1_ID, &br_sha1_vtable);
    br_x509_minimal_set_hash(xc, br_sha256_ID, &br_sha256_vtable);
    br_x509_minimal_set_hash(xc, br_sha384_ID, &br_sha384_vtable);
    br_x509_minimal_set_hash(xc, br_sha512_ID, &br_sha512_vtable);

    br_ssl_engine_set_x509(&cc->eng, &xc->vtable);

    /* TLS 1.2 PRFs */
    br_ssl_engine_set_prf_sha256(&cc->eng, &br_tls12_sha256_prf);
    br_ssl_engine_set_prf_sha384(&cc->eng, &br_tls12_sha384_prf);

    /* 32-bit constant-time symmetric engines */
    br_ssl_engine_set_chacha20(&cc->eng, &br_chacha20_ct_run);
    br_ssl_engine_set_poly1305(&cc->eng, &br_poly1305_ctmul32_run);
    br_ssl_engine_set_chapol(&cc->eng, &br_sslrec_in_chapol_vtable, &br_sslrec_out_chapol_vtable);
    br_ssl_engine_set_aes_ctr(&cc->eng, &br_aes_ct_ctr_vtable);
    br_ssl_engine_set_ghash(&cc->eng, &br_ghash_ctmul32);
    br_ssl_engine_set_gcm(&cc->eng, &br_sslrec_in_gcm_vtable, &br_sslrec_out_gcm_vtable);
    br_ssl_engine_set_aes_cbc(&cc->eng, &br_aes_ct_cbcenc_vtable, &br_aes_ct_cbcdec_vtable);
    br_ssl_engine_set_cbc(&cc->eng, &br_sslrec_in_cbc_vtable, &br_sslrec_out_cbc_vtable);
}

static int tls_sock_read(void* ctx, unsigned char* buf, size_t len) {
    int fd = *(int*)ctx;
    for (;;) {
#ifdef __PSP__
        ssize_t rlen = (ssize_t)sceNetInetRecv(fd, buf, len, 0);
#else
        ssize_t rlen = recv(fd, buf, len, 0);
#endif
        if (rlen <= 0) {
            return -1;
        }
        return (int)rlen;
    }
}

static int tls_sock_write(void* ctx, const unsigned char* buf, size_t len) {
    int fd = *(int*)ctx;
    for (;;) {
#ifdef __PSP__
        ssize_t wlen = (ssize_t)sceNetInetSend(fd, buf, len, 0);
#else
        ssize_t wlen = send(fd, buf, len, 0);
#endif
        if (wlen <= 0) {
            return -1;
        }
        return (int)wlen;
    }
}

static int ascii_strncasecmp(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned char ca = (unsigned char)tolower((unsigned char)a[i]);
        unsigned char cb = (unsigned char)tolower((unsigned char)b[i]);
        if (ca != cb) {
            return (int)ca - (int)cb;
        }
        if (ca == '\0') {
            return 0;
        }
    }
    return 0;
}

static const char* find_header_value(const char* headers, size_t headers_len, const char* name) {
    size_t name_len = strlen(name);
    const char* p = headers;
    const char* end = headers + headers_len;

    while (p < end) {
        const char* line_end = strstr(p, "\r\n");
        if (!line_end || line_end > end) {
            line_end = end;
        }
        if ((size_t)(line_end - p) > name_len &&
            ascii_strncasecmp(p, name, name_len) == 0 &&
            p[name_len] == ':') {
            const char* val = p + name_len + 1;
            while (val < line_end && (*val == ' ' || *val == '\t')) {
                val++;
            }
            return val;
        }
        if (line_end == end) {
            break;
        }
        p = line_end + 2;
    }
    return NULL;
}

/*
 * Decode HTTP/1.1 Transfer-Encoding: chunked body in-place.
 * Returns decoded byte length on success, or (size_t)-1 on malformed input.
 */
static size_t decode_chunked_inplace(char* buf, size_t len) {
    size_t read_pos = 0;
    size_t write_pos = 0;

    while (read_pos < len) {
        /* Parse hex chunk size */
        size_t chunk_size = 0;
        int got_digit = 0;

        while (read_pos < len) {
            char c = buf[read_pos];
            if (c >= '0' && c <= '9') {
                chunk_size = (chunk_size << 4) | (size_t)(c - '0');
                got_digit = 1;
                read_pos++;
            } else if (c >= 'a' && c <= 'f') {
                chunk_size = (chunk_size << 4) | (size_t)(c - 'a' + 10);
                got_digit = 1;
                read_pos++;
            } else if (c >= 'A' && c <= 'F') {
                chunk_size = (chunk_size << 4) | (size_t)(c - 'A' + 10);
                got_digit = 1;
                read_pos++;
            } else {
                break;
            }
        }

        if (!got_digit) {
            return (size_t)-1;
        }

        /* Skip optional chunk extensions until CRLF */
        while (read_pos + 1 < len && !(buf[read_pos] == '\r' && buf[read_pos + 1] == '\n')) {
            read_pos++;
        }
        if (read_pos + 1 >= len) {
            return (size_t)-1;
        }
        read_pos += 2; /* skip \r\n */

        if (chunk_size == 0) {
            break;
        }

        if (read_pos + chunk_size > len) {
            /* Truncated final chunk: copy what is available */
            size_t avail = len - read_pos;
            memmove(buf + write_pos, buf + read_pos, avail);
            write_pos += avail;
            break;
        }

        memmove(buf + write_pos, buf + read_pos, chunk_size);
        write_pos += chunk_size;
        read_pos += chunk_size;

        /* Skip trailing CRLF after chunk payload */
        if (read_pos + 1 < len && buf[read_pos] == '\r' && buf[read_pos + 1] == '\n') {
            read_pos += 2;
        }
    }

    buf[write_pos] = '\0';
    return write_pos;
}

static const char* bearssl_err_hint(int err) {
    switch (err) {
        case BR_ERR_X509_EXPIRED:
            return "Certificate expired/not valid yet - check PSP Date & Time in XMB Settings";
        case BR_ERR_X509_NOT_TRUSTED:
            return "Root CA not trusted";
        case BR_ERR_X509_BAD_SERVER_NAME:
            return "Hostname/SNI mismatch";
        case BR_ERR_IO:
            return "Network I/O timeout or connection closed";
        default:
            return "TLS handshake/transport error";
    }
}

static int perform_direct_https_request(const char* url, const char* post_data,
                                        char** out_body, size_t* out_len) {
    *out_body = NULL;
    *out_len = 0;

    char host[128];
    char path[512];
    uint16_t port = 443;
    parse_url(url, host, sizeof(host), &port, path, sizeof(path));

    struct in_addr addr;
    if (!resolve_hostname_ipv4(host, &addr)) {
        return 500;
    }

#ifdef __PSP__
    int sock = sceNetInetSocket(AF_INET, SOCK_STREAM, 0);
#else
    int sock = socket(AF_INET, SOCK_STREAM, 0);
#endif
    if (sock < 0) {
        PSPRA_LOG("[PSPRA TLS] Failed to create TCP socket.\n");
        return 500;
    }

#ifdef __PSP__
    uint32_t timeout_us = 15000000u; /* PSP sceNetInet uses uint32_t microseconds */
    sceNetInetSetsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout_us, sizeof(timeout_us));
    sceNetInetSetsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout_us, sizeof(timeout_us));
#else
    struct timeval tv;
    tv.tv_sec = 15;
    tv.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif

    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
#ifdef __PSP__
    server_addr.sin_len = sizeof(server_addr);
#endif
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    server_addr.sin_addr = addr;

#ifdef __PSP__
    int conn_res = sceNetInetConnect(sock, (struct sockaddr*)&server_addr, sizeof(server_addr));
#else
    int conn_res = connect(sock, (struct sockaddr*)&server_addr, sizeof(server_addr));
#endif
    if (conn_res < 0) {
        /* Invalidate DNS cache on connect failure in case CDN IP rotated */
        g_cached_valid = 0;
        PSPRA_LOG("[PSPRA TLS] TCP connect failed to %s:%u\n", host, (unsigned int)port);
#ifdef __PSP__
        sceNetInetClose(sock);
#else
        close(sock);
#endif
        return 500;
    }

    /* Initialize BearSSL client + minimal X.509 validator */
    pspra_ssl_client_init_minimal(&g_tls_sc, &g_tls_xc);
    pspra_set_x509_current_time(&g_tls_xc);
    br_ssl_engine_set_buffer(&g_tls_sc.eng, g_tls_iobuf, sizeof(g_tls_iobuf), 0);
    pspra_inject_tls_entropy(&g_tls_sc.eng);

    /* SNI hostname is mandatory for Cloudflare edge routing */
    if (!br_ssl_client_reset(&g_tls_sc, host, 0)) {
        PSPRA_LOG("[PSPRA TLS] br_ssl_client_reset failed (err=%d)\n",
                  br_ssl_engine_last_error(&g_tls_sc.eng));
#ifdef __PSP__
        sceNetInetClose(sock);
#else
        close(sock);
#endif
        return 500;
    }

    br_sslio_context ioc;
    br_sslio_init(&ioc, &g_tls_sc.eng, tls_sock_read, &sock, tls_sock_write, &sock);

    /* Build HTTP/1.1 request headers */
    int is_post = (post_data != NULL && post_data[0] != '\0');
    size_t post_len = is_post ? strlen(post_data) : 0;
    char req_hdr[1024];
    int hdr_len;

    if (is_post) {
        hdr_len = snprintf(req_hdr, sizeof(req_hdr),
                           "POST %s HTTP/1.1\r\n"
                           "Host: %s\r\n"
                           "User-Agent: %s\r\n"
                           "Accept: */*\r\n"
                           "Content-Type: application/x-www-form-urlencoded\r\n"
                           "Content-Length: %lu\r\n"
                           "Connection: close\r\n"
                           "\r\n",
                           path, host, PSPRA_USER_AGENT, (unsigned long)post_len);
    } else {
        hdr_len = snprintf(req_hdr, sizeof(req_hdr),
                           "GET %s HTTP/1.1\r\n"
                           "Host: %s\r\n"
                           "User-Agent: %s\r\n"
                           "Accept: */*\r\n"
                           "Connection: close\r\n"
                           "\r\n",
                           path, host, PSPRA_USER_AGENT);
    }

    if (hdr_len <= 0 || (size_t)hdr_len >= sizeof(req_hdr)) {
        PSPRA_LOG("[PSPRA TLS] HTTP request header buffer overflow.\n");
#ifdef __PSP__
        sceNetInetClose(sock);
#else
        close(sock);
#endif
        return 500;
    }

    if (br_sslio_write_all(&ioc, req_hdr, (size_t)hdr_len) != 0 ||
        (is_post && br_sslio_write_all(&ioc, post_data, post_len) != 0) ||
        br_sslio_flush(&ioc) != 0) {
        int tls_err = br_ssl_engine_last_error(&g_tls_sc.eng);
        PSPRA_LOG("[PSPRA TLS] Handshake/write failed (err=%d: %s)\n",
                  tls_err, bearssl_err_hint(tls_err));
#ifdef __PSP__
        sceNetInetClose(sock);
#else
        close(sock);
#endif
        return 500;
    }

    /* Read complete HTTP response over TLS */
    size_t capacity = 4096;
    size_t total_len = 0;
    char* raw = (char*)malloc(capacity);
    if (!raw) {
#ifdef __PSP__
        sceNetInetClose(sock);
#else
        close(sock);
#endif
        return 500;
    }

    for (;;) {
        if (capacity - total_len < 1024) {
            if (capacity >= PSPRA_HTTP_MAX_RESPONSE_SIZE) {
                PSPRA_LOG("[PSPRA TLS] Response exceeded maximum buffer limit.\n");
                free(raw);
#ifdef __PSP__
                sceNetInetClose(sock);
#else
                close(sock);
#endif
                return 500;
            }
            size_t new_cap = capacity * 2;
            if (new_cap > PSPRA_HTTP_MAX_RESPONSE_SIZE) {
                new_cap = PSPRA_HTTP_MAX_RESPONSE_SIZE;
            }
            char* resized = (char*)realloc(raw, new_cap);
            if (!resized) {
                free(raw);
#ifdef __PSP__
                sceNetInetClose(sock);
#else
                close(sock);
#endif
                return 500;
            }
            raw = resized;
            capacity = new_cap;
        }

        int rlen = br_sslio_read(&ioc, raw + total_len, capacity - total_len - 1);
        if (rlen < 0) {
            break;
        }
        total_len += (size_t)rlen;
    }

    int tls_err = br_ssl_engine_last_error(&g_tls_sc.eng);
#ifdef __PSP__
    sceNetInetClose(sock);
#else
    close(sock);
#endif

    if (total_len == 0) {
        PSPRA_LOG("[PSPRA TLS] Empty response from %s (err=%d: %s)\n",
                  host, tls_err, bearssl_err_hint(tls_err));
        free(raw);
        return 500;
    }

    raw[total_len] = '\0';

    /* Parse HTTP status line: "HTTP/1.1 200 OK" */
    int status_code = 500;
    if (strncmp(raw, "HTTP/", 5) == 0) {
        const char* sp = strchr(raw, ' ');
        if (sp) {
            status_code = atoi(sp + 1);
        }
    }

    char* hdr_end = strstr(raw, "\r\n\r\n");
    if (!hdr_end) {
        PSPRA_LOG("[PSPRA TLS] Malformed HTTP response (missing header terminator).\n");
        free(raw);
        return 500;
    }

    size_t headers_len = (size_t)(hdr_end - raw);
    char* body_start = hdr_end + 4;
    size_t body_len = total_len - (size_t)(body_start - raw);

    /* Detect Transfer-Encoding: chunked or Content-Length */
    int is_chunked = 0;
    const char* te_val = find_header_value(raw, headers_len, "Transfer-Encoding");
    if (te_val && ascii_strncasecmp(te_val, "chunked", 7) == 0) {
        is_chunked = 1;
    }

    long content_length = -1;
    const char* cl_val = find_header_value(raw, headers_len, "Content-Length");
    if (cl_val) {
        content_length = strtol(cl_val, NULL, 10);
    }

    /* Move body to start of buffer so we can return a single compact allocation */
    memmove(raw, body_start, body_len);
    raw[body_len] = '\0';

    if (is_chunked) {
        size_t decoded_len = decode_chunked_inplace(raw, body_len);
        if (decoded_len == (size_t)-1) {
            PSPRA_LOG("[PSPRA TLS] Failed to decode chunked HTTP response body.\n");
            free(raw);
            return 500;
        }
        body_len = decoded_len;
    } else if (content_length >= 0 && (size_t)content_length < body_len) {
        body_len = (size_t)content_length;
        raw[body_len] = '\0';
    }

    *out_body = raw;
    *out_len = body_len;
    return status_code;
}
#endif /* PSPRA_HAS_BEARSSL */

/* ============================================================================
 * Legacy HTTP Proxy Mode (Fallback when proxy_ip is configured in config.ini)
 * ============================================================================ */
static int perform_proxy_http_request(const char* url, const char* post_data,
                                      char** out_body, size_t* out_len) {
    *out_body = NULL;
    *out_len = 0;

#ifdef __PSP__
    int networkSocket = sceNetInetSocket(AF_INET, SOCK_STREAM, 0);
#else
    int networkSocket = socket(AF_INET, SOCK_STREAM, 0);
#endif
    if (networkSocket < 0) {
        PSPRA_LOG("[PSPRA Net] Failed to create proxy socket.\n");
        return 500;
    }

#ifdef __PSP__
    uint32_t timeout_us = 10000000u; /* 10-second socket timeout */
    sceNetInetSetsockopt(networkSocket, SOL_SOCKET, SO_RCVTIMEO, &timeout_us, sizeof(timeout_us));
    sceNetInetSetsockopt(networkSocket, SOL_SOCKET, SO_SNDTIMEO, &timeout_us, sizeof(timeout_us));
#else
    struct timeval tv;
    tv.tv_sec = 10;
    tv.tv_usec = 0;
    setsockopt(networkSocket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(networkSocket, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif

    const pspra_config_t* cfg = pspra_config_get();

    struct sockaddr_in serverAddress;
    memset(&serverAddress, 0, sizeof(serverAddress));
#ifdef __PSP__
    serverAddress.sin_len = sizeof(serverAddress);
#endif
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons((uint16_t)cfg->proxy_port);

    if (inet_pton(AF_INET, cfg->proxy_ip, &serverAddress.sin_addr) <= 0) {
        PSPRA_LOG("[PSPRA Net] Invalid proxy IP address: %s\n", cfg->proxy_ip);
#ifdef __PSP__
        sceNetInetClose(networkSocket);
#else
        close(networkSocket);
#endif
        return 500;
    }

#ifdef __PSP__
    int conn_res = sceNetInetConnect(networkSocket, (struct sockaddr*)&serverAddress, sizeof(serverAddress));
#else
    int conn_res = connect(networkSocket, (struct sockaddr*)&serverAddress, sizeof(serverAddress));
#endif
    if (conn_res < 0) {
        PSPRA_LOG("[PSPRA Net] Proxy connection failed (%s:%d).\n", cfg->proxy_ip, cfg->proxy_port);
#ifdef __PSP__
        sceNetInetClose(networkSocket);
#else
        close(networkSocket);
#endif
        return 500;
    }

    // Protocol: "URL\nPOST_DATA"
#ifdef __PSP__
    sceNetInetSend(networkSocket, url, strlen(url), 0);
    sceNetInetSend(networkSocket, "\n", 1, 0);
    if (post_data != NULL) {
        sceNetInetSend(networkSocket, post_data, strlen(post_data), 0);
    }
    sceNetInetShutdown(networkSocket, SHUT_WR);
#else
    send(networkSocket, url, strlen(url), 0);
    send(networkSocket, "\n", 1, 0);
    if (post_data != NULL) {
        send(networkSocket, post_data, strlen(post_data), 0);
    }
    shutdown(networkSocket, SHUT_WR);
#endif

    size_t capacity = 4096;
    size_t totalReceived = 0;
    char* sResponse = (char*)malloc(capacity);
    if (!sResponse) {
#ifdef __PSP__
        sceNetInetClose(networkSocket);
#else
        close(networkSocket);
#endif
        return 500;
    }

    for (;;) {
#ifdef __PSP__
        ssize_t bytesReceived = (ssize_t)sceNetInetRecv(networkSocket, sResponse + totalReceived,
                                                        capacity - totalReceived - 1, 0);
#else
        ssize_t bytesReceived = recv(networkSocket, sResponse + totalReceived,
                                     capacity - totalReceived - 1, 0);
#endif
        if (bytesReceived <= 0) {
            break;
        }
        totalReceived += (size_t)bytesReceived;

        if (capacity - totalReceived < 1024) {
            if (capacity >= PSPRA_HTTP_MAX_RESPONSE_SIZE) {
                free(sResponse);
#ifdef __PSP__
                sceNetInetClose(networkSocket);
#else
                close(networkSocket);
#endif
                return 500;
            }
            capacity *= 2;
            if (capacity > PSPRA_HTTP_MAX_RESPONSE_SIZE) {
                capacity = PSPRA_HTTP_MAX_RESPONSE_SIZE;
            }
            char* newBuf = (char*)realloc(sResponse, capacity);
            if (!newBuf) {
                free(sResponse);
#ifdef __PSP__
                sceNetInetClose(networkSocket);
#else
                close(networkSocket);
#endif
                return 500;
            }
            sResponse = newBuf;
        }
    }

#ifdef __PSP__
    sceNetInetClose(networkSocket);
#else
    close(networkSocket);
#endif

    if (totalReceived > 0) {
        sResponse[totalReceived] = '\0';
        *out_body = sResponse;
        *out_len = totalReceived;
        return 200;
    } else {
        PSPRA_LOG("[PSPRA Net] Empty response received from proxy.\n");
        free(sResponse);
        return 500;
    }
}

/* ============================================================================
 * Native Offline Cache & Softcore Unlock Queue (ra_cache/)
 * ============================================================================ */
#define PSPRA_CACHE_DIR          "ra_cache"
#define PSPRA_PENDING_QUEUE_FILE "ra_cache/pending_unlocks.txt"
#define PSPRA_MAX_PENDING_LINES  256

static volatile int g_offline_mode = 0;

static void ensure_cache_dir(void) {
#ifdef __PSP__
    sceIoMkdir(PSPRA_CACHE_DIR, 0777);
#else
    mkdir(PSPRA_CACHE_DIR, 0755);
#endif
}

static void sanitize_token(char* s) {
    for (char* p = s; *p != '\0'; p++) {
        if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-') {
            *p = '_';
        }
    }
}

static int extract_param_from_str(const char* src, const char* key, char* out, size_t cap) {
    if (!src || !key || !out || cap == 0) {
        return 0;
    }
    size_t key_len = strlen(key);
    const char* p = src;
    while (*p != '\0') {
        if (strncmp(p, key, key_len) == 0 && p[key_len] == '=') {
            const char* val = p + key_len + 1;
            const char* end = strchr(val, '&');
            size_t len = end ? (size_t)(end - val) : strlen(val);
            if (len >= cap) {
                len = cap - 1;
            }
            memcpy(out, val, len);
            out[len] = '\0';
            return 1;
        }
        const char* next = strchr(p, '&');
        if (!next) {
            break;
        }
        p = next + 1;
    }
    return 0;
}

static int extract_request_param(const char* url, const char* post_data,
                                 const char* key, char* out, size_t cap) {
    if (post_data && extract_param_from_str(post_data, key, out, cap)) {
        return 1;
    }
    if (url) {
        const char* q = strchr(url, '?');
        if (q && extract_param_from_str(q + 1, key, out, cap)) {
            return 1;
        }
    }
    return 0;
}

static int write_cache_file(const char* path, const char* data, size_t len) {
    ensure_cache_dir();
    FILE* fp = fopen(path, "wb");
    if (!fp) {
        PSPRA_LOG("[OfflineCache] Failed to open %s for writing.\n", path);
        return 0;
    }
    size_t written = fwrite(data, 1, len, fp);
    fclose(fp);
    if (written == len) {
        PSPRA_LOG("[OfflineCache] Cached %s (%lu bytes)\n", path, (unsigned long)len);
        return 1;
    }
    PSPRA_LOG("[OfflineCache] Incomplete write to %s (%lu/%lu bytes)\n",
              path, (unsigned long)written, (unsigned long)len);
    return 0;
}

static char* read_cache_file(const char* path, size_t* out_len) {
    FILE* fp = fopen(path, "rb");
    if (!fp) {
        return NULL;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long fsize = ftell(fp);
    if (fsize <= 0 || fsize > PSPRA_HTTP_MAX_RESPONSE_SIZE) {
        fclose(fp);
        return NULL;
    }
    rewind(fp);

    char* buf = (char*)malloc((size_t)fsize + 1);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    size_t nread = fread(buf, 1, (size_t)fsize, fp);
    fclose(fp);
    if (nread != (size_t)fsize) {
        free(buf);
        return NULL;
    }
    buf[nread] = '\0';
    if (out_len) {
        *out_len = nread;
    }
    return buf;
}

static int cache_file_exists(const char* path) {
    FILE* fp = fopen(path, "rb");
    if (!fp) {
        return 0;
    }
    fclose(fp);
    return 1;
}

static int json_has_success_true(const char* body) {
    if (!body) {
        return 0;
    }
    const char* p = body;
    while ((p = strstr(p, "\"Success\"")) != NULL) {
        p += 9; /* skip "Success" */
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == ':') {
            p++;
            while (*p == ' ' || *p == '\t') {
                p++;
            }
            if (strncmp(p, "true", 4) == 0) {
                return 1;
            }
        }
    }
    return 0;
}

static void cache_online_response(const char* url, const char* post_data,
                                  const char* body, size_t body_len) {
    if (!body || body_len == 0) {
        return;
    }
    if (!json_has_success_true(body)) {
        return;
    }

    char action[32] = "";
    if (!extract_request_param(url, post_data, "r", action, sizeof(action))) {
        return;
    }

    char path[128];
    if (strcmp(action, "login2") == 0) {
        snprintf(path, sizeof(path), "%s/login.json", PSPRA_CACHE_DIR);
        write_cache_file(path, body, body_len);
    } else if (strcmp(action, "gameid") == 0) {
        char md5[64] = "";
        if (extract_request_param(url, post_data, "m", md5, sizeof(md5)) && md5[0] != '\0') {
            sanitize_token(md5);
            snprintf(path, sizeof(path), "%s/gameid_%s.json", PSPRA_CACHE_DIR, md5);
            write_cache_file(path, body, body_len);
        }
    } else if (strcmp(action, "achievementsets") == 0) {
        char md5[64] = "";
        char gid[32] = "";
        if (extract_request_param(url, post_data, "m", md5, sizeof(md5)) && md5[0] != '\0') {
            sanitize_token(md5);
            snprintf(path, sizeof(path), "%s/sets_m_%s.json", PSPRA_CACHE_DIR, md5);
            write_cache_file(path, body, body_len);
        } else if (extract_request_param(url, post_data, "g", gid, sizeof(gid)) && gid[0] != '\0') {
            sanitize_token(gid);
            snprintf(path, sizeof(path), "%s/sets_g_%s.json", PSPRA_CACHE_DIR, gid);
            write_cache_file(path, body, body_len);
        }
    } else if (strcmp(action, "patch") == 0) {
        char gid[32] = "";
        char md5[64] = "";
        if (extract_request_param(url, post_data, "g", gid, sizeof(gid)) && gid[0] != '\0') {
            sanitize_token(gid);
            snprintf(path, sizeof(path), "%s/patch_g_%s.json", PSPRA_CACHE_DIR, gid);
            write_cache_file(path, body, body_len);
        } else if (extract_request_param(url, post_data, "m", md5, sizeof(md5)) && md5[0] != '\0') {
            sanitize_token(md5);
            snprintf(path, sizeof(path), "%s/patch_m_%s.json", PSPRA_CACHE_DIR, md5);
            write_cache_file(path, body, body_len);
        }
    } else if (strcmp(action, "startsession") == 0) {
        char gid[32] = "";
        if (extract_request_param(url, post_data, "g", gid, sizeof(gid)) && gid[0] != '\0') {
            sanitize_token(gid);
            snprintf(path, sizeof(path), "%s/session_%s.json", PSPRA_CACHE_DIR, gid);
            write_cache_file(path, body, body_len);
        }
    } else if (strcmp(action, "unlocks") == 0) {
        char gid[32] = "";
        if (extract_request_param(url, post_data, "g", gid, sizeof(gid)) && gid[0] != '\0') {
            sanitize_token(gid);
            snprintf(path, sizeof(path), "%s/unlocks_%s.json", PSPRA_CACHE_DIR, gid);
            write_cache_file(path, body, body_len);
        }
    }
}

static int queue_pending_softcore_unlock(const char* post_data, const char* ach_id) {
    if (!post_data || !ach_id || ach_id[0] == '\0') {
        return 0;
    }

    /* Strictly enforce Softcore-only offline queuing */
    char hc[8] = "0";
    if (extract_param_from_str(post_data, "h", hc, sizeof(hc)) && atoi(hc) != 0) {
        PSPRA_LOG("[OfflineCache] Refused to queue Hardcore unlock (Softcore only).\n");
        return 0;
    }

    ensure_cache_dir();

    /* Deduplicate by achievement ID */
    char needle[40];
    snprintf(needle, sizeof(needle), "a=%s&", ach_id);
    FILE* check_fp = fopen(PSPRA_PENDING_QUEUE_FILE, "r");
    if (check_fp) {
        char line[512];
        while (fgets(line, sizeof(line), check_fp)) {
            if (strstr(line, needle) != NULL) {
                fclose(check_fp);
                return 1; /* Already queued */
            }
        }
        fclose(check_fp);
    }

    FILE* fp = fopen(PSPRA_PENDING_QUEUE_FILE, "a");
    if (!fp) {
        return 0;
    }
    fprintf(fp, "%s\n", post_data);
    fclose(fp);
    PSPRA_LOG("[OfflineCache] Queued Softcore achievement #%s for sync.\n", ach_id);
    return 1;
}

/*
 * Merge locally queued Softcore unlocks from pending_unlocks.txt into an offline
 * startsession JSON response so achievements unlocked offline stay marked as
 * unlocked if the game is closed and reopened before the next Wi-Fi sync.
 */
static void merge_pending_unlocks_into_session(char** body_ptr, size_t* len_ptr) {
    if (!body_ptr || !*body_ptr || !len_ptr) {
        return;
    }

    FILE* fp = fopen(PSPRA_PENDING_QUEUE_FILE, "r");
    if (!fp) {
        return;
    }

    char* unlocks_key = strstr(*body_ptr, "\"Unlocks\"");
    if (!unlocks_key) {
        fclose(fp);
        return;
    }
    char* arr_open = strchr(unlocks_key, '[');
    if (!arr_open) {
        fclose(fp);
        return;
    }
    char* arr_close = strchr(arr_open, ']');
    if (!arr_close) {
        fclose(fp);
        return;
    }

    /* Check if the Unlocks array already has entries */
    int has_existing = 0;
    for (const char* p = arr_open + 1; p < arr_close; p++) {
        if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
            has_existing = 1;
            break;
        }
    }

    /* Build comma-separated list of missing {"ID":<id>,"When":1700000000} entries */
    size_t extra_cap = 512;
    size_t extra_len = 0;
    char* extra = (char*)malloc(extra_cap);
    if (!extra) {
        fclose(fp);
        return;
    }
    extra[0] = '\0';

    char line[512];
    while (fgets(line, sizeof(line), fp)) {
        char ach_id[32] = "";
        if (!extract_param_from_str(line, "a", ach_id, sizeof(ach_id)) || ach_id[0] == '\0') {
            continue;
        }
        /* Skip if this ID is already present in the Unlocks array */
        char id_pat1[48], id_pat2[48];
        snprintf(id_pat1, sizeof(id_pat1), "\"ID\":%s,", ach_id);
        snprintf(id_pat2, sizeof(id_pat2), "\"ID\": %s,", ach_id);
        if ((strstr(arr_open, id_pat1) && strstr(arr_open, id_pat1) < arr_close) ||
            (strstr(arr_open, id_pat2) && strstr(arr_open, id_pat2) < arr_close)) {
            continue;
        }

        char entry[64];
        int elen = snprintf(entry, sizeof(entry), "%s{\"ID\":%s,\"When\":1700000000}",
                            (has_existing || extra_len > 0) ? "," : "", ach_id);
        if (elen <= 0) {
            continue;
        }
        if (extra_len + (size_t)elen + 1 > extra_cap) {
            extra_cap *= 2;
            char* resized = (char*)realloc(extra, extra_cap);
            if (!resized) {
                break;
            }
            extra = resized;
        }
        memcpy(extra + extra_len, entry, (size_t)elen);
        extra_len += (size_t)elen;
        extra[extra_len] = '\0';
    }
    fclose(fp);

    if (extra_len > 0) {
        size_t prefix_len = (size_t)(arr_close - *body_ptr);
        size_t suffix_len = *len_ptr - prefix_len;
        char* merged = (char*)malloc(prefix_len + extra_len + suffix_len + 1);
        if (merged) {
            memcpy(merged, *body_ptr, prefix_len);
            memcpy(merged + prefix_len, extra, extra_len);
            memcpy(merged + prefix_len + extra_len, arr_close, suffix_len);
            merged[prefix_len + extra_len + suffix_len] = '\0';
            free(*body_ptr);
            *body_ptr = merged;
            *len_ptr = prefix_len + extra_len + suffix_len;
        }
    }
    free(extra);
}

static int try_serve_offline_request(const char* url, const char* post_data,
                                     char** out_body, size_t* out_len) {
    char action[32] = "";
    if (!extract_request_param(url, post_data, "r", action, sizeof(action))) {
        return 0;
    }

    char path[128];
    if (strcmp(action, "login2") == 0) {
        snprintf(path, sizeof(path), "%s/login.json", PSPRA_CACHE_DIR);
        *out_body = read_cache_file(path, out_len);
        return (*out_body != NULL) ? 200 : 0;
    }
    if (strcmp(action, "gameid") == 0) {
        char md5[64] = "";
        if (extract_request_param(url, post_data, "m", md5, sizeof(md5)) && md5[0] != '\0') {
            sanitize_token(md5);
            snprintf(path, sizeof(path), "%s/gameid_%s.json", PSPRA_CACHE_DIR, md5);
            *out_body = read_cache_file(path, out_len);
            return (*out_body != NULL) ? 200 : 0;
        }
        return 0;
    }
    if (strcmp(action, "achievementsets") == 0) {
        char md5[64] = "";
        char gid[32] = "";
        if (extract_request_param(url, post_data, "m", md5, sizeof(md5)) && md5[0] != '\0') {
            sanitize_token(md5);
            snprintf(path, sizeof(path), "%s/sets_m_%s.json", PSPRA_CACHE_DIR, md5);
            *out_body = read_cache_file(path, out_len);
            return (*out_body != NULL) ? 200 : 0;
        }
        if (extract_request_param(url, post_data, "g", gid, sizeof(gid)) && gid[0] != '\0') {
            sanitize_token(gid);
            snprintf(path, sizeof(path), "%s/sets_g_%s.json", PSPRA_CACHE_DIR, gid);
            *out_body = read_cache_file(path, out_len);
            return (*out_body != NULL) ? 200 : 0;
        }
        return 0;
    }
    if (strcmp(action, "patch") == 0) {
        char gid[32] = "";
        char md5[64] = "";
        if (extract_request_param(url, post_data, "g", gid, sizeof(gid)) && gid[0] != '\0') {
            sanitize_token(gid);
            snprintf(path, sizeof(path), "%s/patch_g_%s.json", PSPRA_CACHE_DIR, gid);
            *out_body = read_cache_file(path, out_len);
            return (*out_body != NULL) ? 200 : 0;
        }
        if (extract_request_param(url, post_data, "m", md5, sizeof(md5)) && md5[0] != '\0') {
            sanitize_token(md5);
            snprintf(path, sizeof(path), "%s/patch_m_%s.json", PSPRA_CACHE_DIR, md5);
            *out_body = read_cache_file(path, out_len);
            return (*out_body != NULL) ? 200 : 0;
        }
        return 0;
    }
    if (strcmp(action, "unlocks") == 0) {
        char gid[32] = "";
        if (extract_request_param(url, post_data, "g", gid, sizeof(gid)) && gid[0] != '\0') {
            sanitize_token(gid);
            snprintf(path, sizeof(path), "%s/unlocks_%s.json", PSPRA_CACHE_DIR, gid);
            *out_body = read_cache_file(path, out_len);
            if (*out_body != NULL) {
                return 200;
            }
        }
        const char* fallback = "{\"Success\":true,\"UserUnlocks\":[]}";
        size_t flen = strlen(fallback);
        *out_body = (char*)malloc(flen + 1);
        if (*out_body) {
            memcpy(*out_body, fallback, flen + 1);
            *out_len = flen;
            return 200;
        }
        return 0;
    }
    if (strcmp(action, "startsession") == 0) {
        char gid[32] = "";
        if (extract_request_param(url, post_data, "g", gid, sizeof(gid)) && gid[0] != '\0') {
            sanitize_token(gid);
            snprintf(path, sizeof(path), "%s/session_%s.json", PSPRA_CACHE_DIR, gid);
            *out_body = read_cache_file(path, out_len);
            if (*out_body != NULL) {
                merge_pending_unlocks_into_session(out_body, out_len);
                return 200;
            }
        }
        const char* fallback = "{\"Success\":true,\"Unlocks\":[]}";
        size_t flen = strlen(fallback);
        *out_body = (char*)malloc(flen + 1);
        if (*out_body) {
            memcpy(*out_body, fallback, flen + 1);
            *out_len = flen;
            merge_pending_unlocks_into_session(out_body, out_len);
            return 200;
        }
        return 0;
    }
    if (strcmp(action, "ping") == 0) {
        const char* ok = "{\"Success\":true}";
        size_t olen = strlen(ok);
        *out_body = (char*)malloc(olen + 1);
        if (*out_body) {
            memcpy(*out_body, ok, olen + 1);
            *out_len = olen;
            return 200;
        }
        return 0;
    }
    if (strcmp(action, "awardachievement") == 0) {
        char ach_id[32] = "";
        if (extract_request_param(url, post_data, "a", ach_id, sizeof(ach_id)) && ach_id[0] != '\0') {
            if (queue_pending_softcore_unlock(post_data, ach_id)) {
                char resp[128];
                int rlen = snprintf(resp, sizeof(resp),
                                    "{\"Success\":true,\"AchievementID\":%s,\"Score\":0,\"SoftcoreScore\":0}",
                                    ach_id);
                if (rlen > 0) {
                    *out_body = (char*)malloc((size_t)rlen + 1);
                    if (*out_body) {
                        memcpy(*out_body, resp, (size_t)rlen + 1);
                        *out_len = (size_t)rlen;
                        return 200;
                    }
                }
            }
        }
        return 0;
    }

    return 0;
}

void pspra_net_set_offline_mode(int offline) {
    g_offline_mode = offline ? 1 : 0;
}

int pspra_net_is_offline_mode(void) {
    return g_offline_mode ? 1 : 0;
}

int pspra_net_has_offline_cache(const char* rom_md5) {
    if (!rom_md5 || rom_md5[0] == '\0') {
        return 0;
    }
    char login_path[64];
    snprintf(login_path, sizeof(login_path), "%s/login.json", PSPRA_CACHE_DIR);
    if (!cache_file_exists(login_path)) {
        return 0;
    }

    char clean_md5[64];
    strncpy(clean_md5, rom_md5, sizeof(clean_md5) - 1);
    clean_md5[sizeof(clean_md5) - 1] = '\0';
    sanitize_token(clean_md5);

    char cache_path[128];
    snprintf(cache_path, sizeof(cache_path), "%s/sets_m_%s.json", PSPRA_CACHE_DIR, clean_md5);
    if (cache_file_exists(cache_path)) {
        return 1;
    }
    snprintf(cache_path, sizeof(cache_path), "%s/gameid_%s.json", PSPRA_CACHE_DIR, clean_md5);
    if (cache_file_exists(cache_path)) {
        return 1;
    }
    snprintf(cache_path, sizeof(cache_path), "%s/patch_m_%s.json", PSPRA_CACHE_DIR, clean_md5);
    return cache_file_exists(cache_path);
}

int pspra_net_get_pending_unlock_count(void) {
    FILE* fp = fopen(PSPRA_PENDING_QUEUE_FILE, "r");
    if (!fp) {
        return 0;
    }
    int count = 0;
    char line[512];
    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, "r=awardachievement", 18) == 0) {
            count++;
        }
    }
    fclose(fp);
    return count;
}

static int perform_live_request(const char* url, const char* post_data,
                                char** out_body, size_t* out_len) {
    if (pspra_config_is_proxy_active()) {
        return perform_proxy_http_request(url, post_data, out_body, out_len);
    }
#ifdef PSPRA_HAS_BEARSSL
    return perform_direct_https_request(url, post_data, out_body, out_len);
#else
    PSPRA_LOG("[PSPRA Net] Error: Direct HTTPS requires BearSSL; configure proxy_ip in config.ini.\n");
    return 500;
#endif
}

int pspra_net_sync_pending_unlocks(int* out_synced, int* out_failed) {
    if (out_synced) *out_synced = 0;
    if (out_failed) *out_failed = 0;

    FILE* fp = fopen(PSPRA_PENDING_QUEUE_FILE, "r");
    if (!fp) {
        return 1;
    }

    char* lines[PSPRA_MAX_PENDING_LINES];
    int count = 0;
    char buf[512];

    while (count < PSPRA_MAX_PENDING_LINES && fgets(buf, sizeof(buf), fp)) {
        size_t len = strlen(buf);
        while (len > 0 && (buf[len - 1] == '\r' || buf[len - 1] == '\n')) {
            buf[--len] = '\0';
        }
        if (len == 0 || strncmp(buf, "r=awardachievement", 18) != 0) {
            continue;
        }
        lines[count] = (char*)malloc(len + 1);
        if (lines[count]) {
            memcpy(lines[count], buf, len + 1);
            count++;
        }
    }
    fclose(fp);

    if (count == 0) {
        remove(PSPRA_PENDING_QUEUE_FILE);
        return 1;
    }

    int synced = 0;
    int failed = 0;
    int keep[PSPRA_MAX_PENDING_LINES];

    for (int i = 0; i < count; i++) {
        char* resp = NULL;
        size_t resp_len = 0;
        int code = perform_live_request("https://retroachievements.org/dorequest.php",
                                        lines[i], &resp, &resp_len);

        if (code == 200 && resp != NULL &&
            (json_has_success_true(resp) ||
             strstr(resp, "User already has") != NULL)) {
            keep[i] = 0;
            synced++;
        } else {
            keep[i] = 1;
            failed++;
        }

        if (resp) {
            free(resp);
        }
    }

    if (failed == 0) {
        remove(PSPRA_PENDING_QUEUE_FILE);
    } else {
        FILE* out_fp = fopen(PSPRA_PENDING_QUEUE_FILE, "w");
        if (out_fp) {
            for (int i = 0; i < count; i++) {
                if (keep[i]) {
                    fprintf(out_fp, "%s\n", lines[i]);
                }
            }
            fclose(out_fp);
        }
    }

    for (int i = 0; i < count; i++) {
        free(lines[i]);
    }

    if (out_synced) *out_synced = synced;
    if (out_failed) *out_failed = failed;
    return (failed == 0) ? 1 : 0;
}

static void process_next_pending_slot(void) {
    int slot_idx = -1;
    char url_copy[512];
    const char* post_data_ptr = NULL;

    lock_queue();
    for (int i = 0; i < PSPRA_NET_QUEUE_SIZE; i++) {
        int idx = (g_worker_idx + i) % PSPRA_NET_QUEUE_SIZE;
        if (g_queue[idx].status == SLOT_PENDING_IO) {
            slot_idx = idx;
            g_worker_idx = (idx + 1) % PSPRA_NET_QUEUE_SIZE;
            strncpy(url_copy, g_queue[idx].url, sizeof(url_copy) - 1);
            url_copy[sizeof(url_copy) - 1] = '\0';
            post_data_ptr = g_queue[idx].post_data;
            break;
        }
    }
    unlock_queue();

    if (slot_idx < 0) {
        return;
    }

    char* response_body = NULL;
    size_t response_len = 0;
    int status_code = 500;

    if (g_offline_mode) {
        int offline_code = try_serve_offline_request(url_copy, post_data_ptr,
                                                     &response_body, &response_len);
        status_code = (offline_code > 0) ? offline_code : 500;
    } else {
        status_code = perform_live_request(url_copy, post_data_ptr,
                                           &response_body, &response_len);
        if (status_code == 200 && response_body != NULL) {
            cache_online_response(url_copy, post_data_ptr, response_body, response_len);
        } else {
            /* Automatic fallback to offline cache / Softcore queue if Wi-Fi drops mid-game */
            if (response_body) {
                free(response_body);
                response_body = NULL;
                response_len = 0;
            }
            int offline_code = try_serve_offline_request(url_copy, post_data_ptr,
                                                         &response_body, &response_len);
            if (offline_code > 0) {
                status_code = offline_code;
            }
        }
    }

    lock_queue();
    g_queue[slot_idx].response_body = response_body;
    g_queue[slot_idx].response_len = response_len;
    g_queue[slot_idx].http_status_code = status_code;
    g_queue[slot_idx].status = SLOT_COMPLETED_IO;
    unlock_queue();
}

#ifdef __PSP__
static int net_worker_thread(SceSize args, void* argp) {
    (void)args;
    (void)argp;

    while (g_net_running) {
        wait_work();
        if (!g_net_running) {
            break;
        }
        process_next_pending_slot();
    }

    sceKernelExitThread(0);
    return 0;
}
#else
static void* net_worker_thread(void* arg) {
    (void)arg;

    while (g_net_running) {
        wait_work();
        if (!g_net_running) {
            break;
        }
        process_next_pending_slot();
    }

    return NULL;
}
#endif

int pspra_net_init(void) {
    if (g_net_running) {
        return 1;
    }

    memset(g_queue, 0, sizeof(g_queue));
    g_write_idx = 0;
    g_worker_idx = 0;
    g_dispatch_idx = 0;
    g_net_running = 1;

#ifdef __PSP__
    g_queue_mutex = sceKernelCreateSema("PSPRA_NetMutex", 0, 1, 1, NULL);
    if (g_queue_mutex < 0) {
        PSPRA_LOG("[NetAsync] Failed to create queue mutex semaphore.\n");
        g_net_running = 0;
        return 0;
    }

    g_work_sema = sceKernelCreateSema("PSPRA_NetWork", 0, 0, PSPRA_NET_QUEUE_SIZE, NULL);
    if (g_work_sema < 0) {
        PSPRA_LOG("[NetAsync] Failed to create work semaphore.\n");
        sceKernelDeleteSema(g_queue_mutex);
        g_queue_mutex = -1;
        g_net_running = 0;
        return 0;
    }

    /* 40 KB stack for TLS handshake and X.509 i31 verification frames */
    g_worker_thid = sceKernelCreateThread("PSPRA_NetWorker", net_worker_thread,
                                          0x28, 0xA000, PSP_THREAD_ATTR_USER, NULL);
    if (g_worker_thid < 0) {
        PSPRA_LOG("[NetAsync] Failed to create network worker thread.\n");
        sceKernelDeleteSema(g_work_sema);
        sceKernelDeleteSema(g_queue_mutex);
        g_work_sema = -1;
        g_queue_mutex = -1;
        g_net_running = 0;
        return 0;
    }

    sceKernelStartThread(g_worker_thid, 0, NULL);
#else
    if (pthread_mutex_init(&g_queue_mutex, NULL) != 0) {
        PSPRA_LOG("[NetAsync] Failed to initialize queue mutex.\n");
        g_net_running = 0;
        return 0;
    }

    if (sem_init(&g_work_sema, 0, 0) != 0) {
        PSPRA_LOG("[NetAsync] Failed to initialize work semaphore.\n");
        pthread_mutex_destroy(&g_queue_mutex);
        g_net_running = 0;
        return 0;
    }

    if (pthread_create(&g_worker_thread, NULL, net_worker_thread, NULL) != 0) {
        PSPRA_LOG("[NetAsync] Failed to create network worker thread.\n");
        sem_destroy(&g_work_sema);
        pthread_mutex_destroy(&g_queue_mutex);
        g_net_running = 0;
        return 0;
    }
#endif

    PSPRA_LOG("[NetAsync] Background network worker initialized.\n");
    return 1;
}

void pspra_net_shutdown(void) {
    if (!g_net_running) {
        return;
    }

    g_net_running = 0;
    signal_work();

#ifdef __PSP__
    if (g_worker_thid >= 0) {
        sceKernelWaitThreadEnd(g_worker_thid, NULL);
        sceKernelDeleteThread(g_worker_thid);
        g_worker_thid = -1;
    }
    if (g_work_sema >= 0) {
        sceKernelDeleteSema(g_work_sema);
        g_work_sema = -1;
    }
    if (g_queue_mutex >= 0) {
        sceKernelDeleteSema(g_queue_mutex);
        g_queue_mutex = -1;
    }
#else
    pthread_join(g_worker_thread, NULL);
    sem_destroy(&g_work_sema);
    pthread_mutex_destroy(&g_queue_mutex);
#endif

    for (int i = 0; i < PSPRA_NET_QUEUE_SIZE; i++) {
        if (g_queue[i].post_data) {
            free(g_queue[i].post_data);
            g_queue[i].post_data = NULL;
        }
        if (g_queue[i].response_body) {
            free(g_queue[i].response_body);
            g_queue[i].response_body = NULL;
        }
        g_queue[i].status = SLOT_FREE;
    }

    PSPRA_LOG("[NetAsync] Background network worker shut down.\n");
}

void pspra_net_process_completed(void) {
    if (!g_net_running) {
        return;
    }

    int start_idx = g_dispatch_idx;
    for (int i = 0; i < PSPRA_NET_QUEUE_SIZE; i++) {
        int idx = (start_idx + i) % PSPRA_NET_QUEUE_SIZE;

        // Fast lock-free check to avoid 16 kernel semaphore syscalls per frame when idle
        if (g_queue[idx].status != SLOT_COMPLETED_IO) {
            continue;
        }

        rc_client_server_callback_t cb = NULL;
        void* cb_data = NULL;
        char* resp_body = NULL;
        size_t resp_len = 0;
        int status_code = 500;

        lock_queue();
        if (g_queue[idx].status == SLOT_COMPLETED_IO) {
            cb = g_queue[idx].callback;
            cb_data = g_queue[idx].callback_data;
            resp_body = g_queue[idx].response_body;
            resp_len = g_queue[idx].response_len;
            status_code = g_queue[idx].http_status_code;

            if (g_queue[idx].post_data) {
                free(g_queue[idx].post_data);
                g_queue[idx].post_data = NULL;
            }
            g_queue[idx].response_body = NULL;
            g_queue[idx].response_len = 0;
            g_queue[idx].callback = NULL;
            g_queue[idx].callback_data = NULL;
            g_queue[idx].status = SLOT_FREE;
            g_dispatch_idx = (idx + 1) % PSPRA_NET_QUEUE_SIZE;
        }
        unlock_queue();

        if (cb != NULL) {
            rc_api_server_response_t server_res;
            memset(&server_res, 0, sizeof(server_res));
            server_res.body = resp_body;
            server_res.body_length = resp_len;
            server_res.http_status_code = status_code;

            cb(&server_res, cb_data);

            if (resp_body) {
                free(resp_body);
            }
        }
    }
}

void pspra_server_call(const rc_api_request_t* request,
                       rc_client_server_callback_t callback,
                       void* callback_data,
                       rc_client_t* client) {
    (void)client;

    if (!g_net_running) {
        PSPRA_LOG("[NetAsync] Error: Network subsystem not initialized.\n");
        rc_api_server_response_t server_res;
        memset(&server_res, 0, sizeof(server_res));
        server_res.http_status_code = 500;
        callback(&server_res, callback_data);
        return;
    }

    int slot_idx = -1;

    lock_queue();
    for (int i = 0; i < PSPRA_NET_QUEUE_SIZE; i++) {
        int idx = (g_write_idx + i) % PSPRA_NET_QUEUE_SIZE;
        if (g_queue[idx].status == SLOT_FREE) {
            slot_idx = idx;
            g_write_idx = (idx + 1) % PSPRA_NET_QUEUE_SIZE;

            strncpy(g_queue[idx].url, request->url, sizeof(g_queue[idx].url) - 1);
            g_queue[idx].url[sizeof(g_queue[idx].url) - 1] = '\0';

            if (request->post_data != NULL) {
                size_t len = strlen(request->post_data) + 1;
                g_queue[idx].post_data = (char*)malloc(len);
                if (g_queue[idx].post_data) {
                    memcpy(g_queue[idx].post_data, request->post_data, len);
                }
            } else {
                g_queue[idx].post_data = NULL;
            }

            g_queue[idx].callback = callback;
            g_queue[idx].callback_data = callback_data;
            g_queue[idx].response_body = NULL;
            g_queue[idx].response_len = 0;
            g_queue[idx].http_status_code = 0;
            g_queue[idx].status = SLOT_PENDING_IO;
            break;
        }
    }
    unlock_queue();

    if (slot_idx < 0) {
        PSPRA_LOG("[NetAsync] Error: Request queue is full (8/8 slots busy).\n");
        rc_api_server_response_t server_res;
        memset(&server_res, 0, sizeof(server_res));
        server_res.http_status_code = 500;
        callback(&server_res, callback_data);
        return;
    }

    PSPRA_LOG("[NetAsync] Queued request (slot #%d)\n", slot_idx);
    signal_work();
}
