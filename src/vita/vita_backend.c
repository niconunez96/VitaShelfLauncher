#include "vita_backend.h"
#include "update_install.h"
#include "update_log.h"
#include "image_batch_transport.h"
#include "image_service.h"
#include "i18n.h"
#include "tls_diagnostics.h"

#include <curl/curl.h>
#include <openssl/err.h>
#include <openssl/rand.h>
#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/promoterutil.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>
#include <zip.h>

#include <ctype.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>

#define VP_STAGE_DIR "ux0:data/vitashelflauncher/staging/latest"
#define VP_COVER_SOURCE_LIMIT (8 * 1024 * 1024)
#define VP_COVER_SOURCE_PATH "ux0:data/vitashelflauncher/cache/covers/.source-image"
/* Large libcurl and socket buffers keep the Vita's Wi-Fi link from stalling on big ROMs. */
#define VP_TRANSFER_BUFFER_SIZE (512 * 1024)
/* Progress callbacks are throttled so UI redraws do not slow the transfer down. */
#define VP_TRANSFER_PROGRESS_INTERVAL_US (100 * 1000ULL)
#define VP_ADRENALINE_EBOOT "ux0:/app/PSPEMUCFW/eboot.bin"
#define VP_PSP_PLUGIN_SOURCE "app0:psp/vitashelf.prx"
#define VP_PSP_SE_ROOT "ux0:/pspemu/seplugins"
#define VP_PSP_PLUGIN_TARGET "ux0:/pspemu/seplugins/vitashelf.prx"
#define VP_PSP_PLUGIN_PSP_PATH "ms0:/seplugins/vitashelf.prx"
#define VP_PSP_PLUGIN_LINE_CLASSIC "ms0:/seplugins/vitashelf.prx 1"
#define VP_PSP_PLUGIN_LINE_EPI "xmb, ms0:/seplugins/vitashelf.prx, on"
#define VP_PSP_PLUGIN_LEGACY_NAME "vitashelflauncher_pspboot.prx"
#define VP_PSP_PLUGIN_LEGACY_TARGET "ux0:/pspemu/seplugins/vitashelflauncher_pspboot.prx"
#define VP_PSP_VSH_PLUGINS "ux0:/pspemu/seplugins/vsh.txt"
#define VP_PSP_EPI_PLUGINS "ux0:/pspemu/seplugins/EPIplugins.txt"
#define VP_PSP_SE_PLUGINS "ux0:/pspemu/seplugins/plugins.txt"
#define VP_PSP_BOOT_REQUEST "ux0:/pspemu/VitaShelfLauncher/boot.txt"
#define VP_PSP_PLUGIN_LOG "ux0:data/vitashelflauncher/psp-plugin.log"

typedef struct {
    char *buffer;
    size_t capacity;
    size_t used;
    bool truncated;
} ResponseBuffer;

typedef struct {
    SceUID fd;
} DownloadFile;

/* Short-lived request handles share one connection cache, so each cover request
 * reuses the TCP/TLS connection to its origin. Headers and callbacks remain
 * per-handle, so a bearer token can never carry over to another request. */
static CURLSH *http_connection_share = NULL;

void vp_vita_http_share_init(void) {
    if (http_connection_share != NULL) return;
    http_connection_share = curl_share_init();
    if (http_connection_share == NULL) return;
    if (curl_share_setopt(http_connection_share, CURLSHOPT_SHARE,
                          CURL_LOCK_DATA_CONNECT) != CURLSHE_OK) {
        (void)curl_share_cleanup(http_connection_share);
        http_connection_share = NULL;
    }
}

void vp_vita_http_share_cleanup(void) {
    if (http_connection_share == NULL) return;
    (void)curl_share_cleanup(http_connection_share);
    http_connection_share = NULL;
}

static CURL *vp_vita_easy_init_shared(void) {
    CURL *curl = curl_easy_init();
    if (curl != NULL && http_connection_share != NULL)
        (void)curl_easy_setopt(curl, CURLOPT_SHARE, http_connection_share);
    return curl;
}

/* Release retained TLS resources at the batch's download/upload boundaries. */
static void reset_transform_connection_cache(bool before_upload) {
    bool had_cache = http_connection_share != NULL;
    int cleanup_result = -1;
    FILE *log;
    if (had_cache) {
        cleanup_result = (int)curl_share_cleanup(http_connection_share);
        if (cleanup_result == CURLSHE_OK) {
            http_connection_share = NULL;
            vp_vita_http_share_init();
        }
        /* A refused cleanup leaves the existing share valid and unchanged. */
    }
    (void)sceIoMkdir("ux0:data", 0777);
    (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
    log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log != NULL) {
        (void)fprintf(log, "event=image-service stage=transform-cache-reset phase=%s cache_before=%d "
                      "cleanup_attempted=%d cleanup_result=%d released=%d cache_after=%d\n",
                      before_upload ? "source-to-upload" : "upload-to-source",
                      had_cache ? 1 : 0, had_cache ? 1 : 0, cleanup_result,
                      had_cache && cleanup_result == CURLSHE_OK ? 1 : 0,
                      http_connection_share != NULL ? 1 : 0);
        fclose(log);
    }
}

typedef struct {
    SceUID fd;
    size_t used;
    size_t limit;
    bool exceeded;
} LimitedDownloadFile;

typedef struct {
    VpTransferProgressFn callback;
    void *context;
    uint64_t last_report_us;
    bool reported;
} TransferProgress;

/* Transfers run on the single UI thread, so this avoids an oversized Vita stack frame. */
static char extract_block[8192];
/* RomM cover paths carry a timestamp with a literal space; libcurl rejects such URLs. */
static char transfer_url[VP_URL * 3];
static char transform_url[VP_URL * 3];
static char last_error[VP_TEXT];
static pthread_mutex_t last_error_mutex = PTHREAD_MUTEX_INITIALIZER;

/* Workers write errors while the UI thread formats notifications. Callers own
 * the destination, so two readers can never overwrite each other's text. */
void vp_vita_last_error(char *destination, size_t capacity) {
    if (destination == NULL || capacity == 0) return;
    pthread_mutex_lock(&last_error_mutex);
    (void)snprintf(destination, capacity, "%s",
                   last_error[0] != '\0' ? last_error : "sin detalle");
    pthread_mutex_unlock(&last_error_mutex);
}

static void store_last_error(const char *message) {
    pthread_mutex_lock(&last_error_mutex);
    if (message == NULL || message[0] == '\0') last_error[0] = '\0';
    else (void)snprintf(last_error, sizeof(last_error), "%.190s", message);
    pthread_mutex_unlock(&last_error_mutex);
}

void vp_vita_set_error(const char *message) {
    const char *translated = message != NULL ? vp_tr(message) : NULL;
    store_last_error(translated);
}

static void record_psp_plugin_event(const char *step, int code) {
    FILE *log;
    (void)sceIoMkdir("ux0:data", 0777);
    (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
    log = fopen(VP_PSP_PLUGIN_LOG, "a");
    if (log == NULL) return;
    (void)fprintf(log, "step=%s code=0x%08X source=%s target=%s\n",
                  step != NULL ? step : "?", (unsigned int)code,
                  VP_PSP_PLUGIN_SOURCE, VP_PSP_PLUGIN_TARGET);
    fclose(log);
}

static bool psp_plugin_copy_failed(const char *step, int code) {
    char message[VP_TEXT];
    record_psp_plugin_event(step, code);
    (void)snprintf(message, sizeof(message),
                   "No se pudo instalar el complemento PSP en seplugins: %s (0x%08X)",
                   step != NULL ? step : "?", (unsigned int)code);
    vp_vita_set_error(message);
    return false;
}

static void set_last_error(CURLcode result, long status, const char *response, bool truncated) {
    char message[VP_TEXT];
    const char *detail;
    message[0] = '\0';
    if (truncated) {
        (void)snprintf(message, sizeof(message),
                       "Respuesta demasiado grande (%u KiB); revisa network.log",
                       (unsigned)(VP_FETCH_RESPONSE_SIZE / 1024));
    } else if (result != CURLE_OK) {
        (void)snprintf(message, sizeof(message), "Red: %s", curl_easy_strerror(result));
    } else if (status == 422 && response != NULL &&
               (detail = strstr(response, "\"msg\":\"")) != NULL) {
        detail += strlen("\"msg\":\"");
        (void)snprintf(message, sizeof(message), "HTTP 422: %.96s", detail);
    } else if (status < 200 || status >= 300) {
        (void)snprintf(message, sizeof(message), "HTTP %ld", status);
    }
    vp_vita_set_error(message);
}

static void record_http_failure(const char *url, CURLcode result, long status, const char *response,
                                bool truncated) {
    FILE *log;
    if (result == CURLE_OK && status >= 200 && status < 300) return;
    (void)sceIoMkdir("ux0:data", 0777);
    (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
    log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log == NULL) return;
    (void)fprintf(log, "url=%s\ncurl=%d (%s)\nhttp=%ld\ntruncated=%d\nbody=%.1024s\n---\n",
                  url != NULL ? url : "(null)", (int)result, curl_easy_strerror(result), status,
                  truncated ? 1 : 0, response != NULL ? response : "");
    fclose(log);
}

static bool valid_bearer_token(const char *token) {
    return token == NULL || (strchr(token, '\r') == NULL && strchr(token, '\n') == NULL);
}

void vp_vita_log_image_event(VpImageLogStage stage, int curl_code, long status, bool truncated) {
    static const char *const stages[] = {
        "service-http", "health-start", "health-ok", "health-failed",
        "challenge", "session", "auth-ok", "auth-failed", "auth-cached"
    };
    FILE *log;
    if ((unsigned)stage >= sizeof(stages) / sizeof(stages[0])) return;
    (void)sceIoMkdir("ux0:data", 0777);
    (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
    log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log == NULL) return;
    /* One record per write; omit all remote-controlled text and authentication data. */
    if (stage == VP_IMAGE_LOG_SERVICE_HTTP || stage == VP_IMAGE_LOG_CHALLENGE ||
        stage == VP_IMAGE_LOG_SESSION) {
        (void)fprintf(log, "event=image-service stage=%s curl=%d (%s) http=%ld truncated=%d\n",
                      stages[stage], curl_code, curl_easy_strerror((CURLcode)curl_code),
                      status, truncated ? 1 : 0);
    } else {
        (void)fprintf(log, "event=image-service stage=%s\n", stages[stage]);
    }
    fclose(log);
}

/* Fixed labels and numeric values only; never log URLs, tokens or response bodies. */
static void log_http_perf(const VpRommConfig *config, const char *stage,
                          CURLcode code, long status,
                          double total_s, double connect_s, double appconnect_s,
                          unsigned long long bytes) {
    static unsigned long sequence;
    FILE *log;
    if (config == NULL || !config->http_debug) return;
    (void)sceIoMkdir("ux0:data", 0777);
    (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
    log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log == NULL) return;
    (void)fprintf(log, "event=http-perf stage=%s seq=%lu shared=%d reused=%d "
                       "total_ms=%.3f connect_ms=%.3f tls_ms=%.3f bytes=%llu curl=%d http=%ld\n",
                  stage, ++sequence, http_connection_share != NULL ? 1 : 0,
                  (connect_s <= 0.001 && appconnect_s <= 0.001) ? 1 : 0,
                  total_s * 1000.0, connect_s * 1000.0, appconnect_s * 1000.0,
                  bytes, (int)code, status);
    fclose(log);
}

void vp_vita_log_sync_start(const VpRommConfig *config) {
    FILE *log;
    if (config == NULL || !config->http_debug) return;
    (void)sceIoMkdir("ux0:data", 0777);
    (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
    log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log == NULL) return;
    (void)fprintf(log, "event=http-perf stage=sync-start\n");
    fclose(log);
}

void vp_vita_log_sync_end(const VpRommConfig *config, unsigned long long elapsed_us,
                          unsigned long total, unsigned long ready, unsigned long failed) {
    FILE *log;
    if (config == NULL || !config->http_debug) return;
    (void)sceIoMkdir("ux0:data", 0777);
    (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
    log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log == NULL) return;
    (void)fprintf(log, "event=http-perf stage=sync-end elapsed_ms=%.3f total=%lu ready=%lu failed=%lu\n",
                  (double)elapsed_us / 1000.0, total, ready, failed);
    fclose(log);
}

static const char *tls_error_reason(const char *detail) {
    static const char *const reasons[] = {
        "SSL_ERROR_SYSCALL", "SSL_ERROR_SSL", "unsupported protocol",
        "no protocols available", "no shared cipher", "no ciphers available",
        "wrong version number", "alert protocol version", "alert handshake failure",
        "alert internal error", "certificate verify failed", "unexpected eof",
        "legacy sigalg disallowed", "failed setting cipher list",
        "unable to get local issuer certificate", "Insufficient randomness",
        "Error determining ALPN", "Error setting ALPN", "Failed set SNI",
        "TLS connect error", "error adding trust anchors", "error setting certificate file",
        "error setting certificate verify locations"
    };
    size_t index;
    if (detail != NULL) {
        for (index = 0; index < sizeof(reasons) / sizeof(reasons[0]); index++) {
            if (strstr(detail, reasons[index]) != NULL) return reasons[index];
        }
    }
    return "unavailable";
}

void vp_vita_log_tls_details(const char *detail, int rng_ready, int errorbuffer_result) {
    const curl_version_info_data *versions = curl_version_info(CURLVERSION_NOW);
    const char *cursor = detail;
    const char *reason;
    unsigned long code = 0;
    bool code_present = false;
    FILE *log;
    /* The error buffer may contain hosts or credentials. Decode only an exact
     * OpenSSL error code and look its reason up in the local library. */
    while (cursor != NULL && (cursor = strstr(cursor, "error:")) != NULL) {
        cursor += 6;
        if (strspn(cursor, "0123456789abcdefABCDEF") == 8U && cursor[8] == ':') {
            code = strtoul(cursor, NULL, 16);
            code_present = true;
            break;
        }
    }
    reason = code != 0 ? ERR_reason_error_string(code) : NULL;
    (void)sceIoMkdir("ux0:data", 0777);
    (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
    log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log == NULL) return;
    (void)fprintf(log, "event=image-service curl_version=%.96s ssl_version=%.96s "
                  "tls_detail=%s openssl_error=%08lx openssl_error_present=%d reason=%.128s "
                  "errorbuffer_nonempty=%d errorbuffer_result=%d rng_ready=%d\n",
                  versions != NULL && versions->version != NULL ? versions->version : "unavailable",
                  versions != NULL && versions->ssl_version != NULL ? versions->ssl_version : "unavailable",
                  tls_error_reason(detail), code, code_present ? 1 : 0,
                  reason != NULL ? reason : "unavailable", detail != NULL && *detail != '\0' ? 1 : 0,
                  errorbuffer_result, rng_ready);
    fclose(log);
}

static void record_raw_tls_text(const char *data, size_t size) {
    FILE *log;
    size_t retained;
    if (data == NULL || size == 0) return;
    /* The caller enforces the config opt-in. Text may contain private URLs. */
    log = fopen("ux0:data/vitashelflauncher/tls-debug.log", "ab");
    if (log == NULL) return;
    retained = size < 4096U ? size : 4096U;
    (void)fprintf(log, "[curl-text bytes=%lu retained=%lu]\n",
                  (unsigned long)size, (unsigned long)retained);
    (void)fwrite(data, 1, retained, log);
    (void)fprintf(log, "\n%s", retained < size ? "[truncated]\n" : "");
    fclose(log);
}

static bool record_tls_clienthello(const unsigned char *data, size_t size) {
    size_t offset, length, index;
    FILE *log;
    /* OpenSSL's message callback supplies a handshake message, not a TLS record.
     * Require a complete bounded ClientHello, never arbitrary TLS ciphertext. */
    if (data == NULL || size < 45U || size > 16384U || data[0] != 1U ||
        data[4] != 3U || data[5] > 3U) return false;
    length = ((size_t)data[1] << 16) | ((size_t)data[2] << 8) | data[3];
    if (length != size - 4U || data[38] > 32U) return false;
    offset = 39U + data[38];
    if (offset + 2U > size) return false;
    length = ((size_t)data[offset] << 8) | data[offset + 1U];
    offset += 2U;
    if (length < 2U || length % 2U != 0 || length > size - offset) return false;
    offset += length;
    if (offset == size) return false;
    length = data[offset++];
    if (length == 0 || length > size - offset) return false;
    offset += length;
    if (offset < size) {
        if (size - offset < 2U) return false;
        length = ((size_t)data[offset] << 8) | data[offset + 1U];
        offset += 2U;
        if (length != size - offset) return false;
        while (offset < size) {
            if (size - offset < 4U) return false;
            length = ((size_t)data[offset + 2U] << 8) | data[offset + 3U];
            offset += 4U;
            if (length > size - offset) return false;
            offset += length;
        }
    }
    log = fopen("ux0:data/vitashelflauncher/tls-clienthello.log", "a");
    if (log == NULL) return false;
    (void)fprintf(log, "[tls-clienthello bytes=%lu]\n", (unsigned long)size);
    for (index = 0; index < size; index++) {
        (void)fprintf(log, "%02x%c", (unsigned)data[index],
                      (index + 1U) % 16U == 0 || index + 1U == size ? '\n' : ' ');
    }
    fclose(log);
    return true;
}

static int tls_debug(CURL *curl, curl_infotype type, char *data, size_t size, void *context) {
    static const char *const labels[] = {
        "SSL_ERROR_SYSCALL", "SSL_ERROR_ZERO_RETURN", "SSL_ERROR_SSL"
    };
    char line[256];
    size_t length, index;
    FILE *log;
    VpTlsTrace *trace = context;
    (void)curl;
    if (type == CURLINFO_SSL_DATA_OUT) {
        if (trace != NULL && trace->raw_text && !trace->clienthello_captured)
            trace->clienthello_captured = record_tls_clienthello((const unsigned char *)data, size);
        return 0;
    }
    /* Debug callbacks receive decrypted credentials and bodies too. Drop those
     * types before either the filtered or opt-in raw-text logger sees data. */
    if (type != CURLINFO_TEXT || data == NULL || size == 0) return 0;
    if (trace != NULL && trace->raw_text) record_raw_tls_text(data, size);
    length = size < sizeof(line) - 1U ? size : sizeof(line) - 1U;
    memcpy(line, data, length);
    line[length] = '\0';
    if (strstr(line, "OpenSSL SSL_connect:") == NULL) return 0;
    for (index = 0; index < sizeof(labels) / sizeof(labels[0]); index++) {
        if (strstr(line, labels[index]) == NULL) continue;
        (void)sceIoMkdir("ux0:data", 0777);
        (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
        log = fopen("ux0:data/vitashelflauncher/network.log", "a");
        if (log != NULL) {
            (void)fprintf(log, "event=image-service tls_trace=%s\n", labels[index]);
            fclose(log);
        }
        break;
    }
    return 0;
}

CURLcode vp_vita_configure_debug_tls_version(CURL *curl, bool tls12_only) {
    FILE *log;
    CURLcode result;
    if (!tls12_only) return CURLE_OK;
    /* A minimum alone still permits TLS 1.3. This experiment fixes both bounds. */
    result = curl_easy_setopt(curl, CURLOPT_SSLVERSION,
                             (long)(CURL_SSLVERSION_TLSv1_2 | CURL_SSLVERSION_MAX_TLSv1_2));
    log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log != NULL) {
        (void)fprintf(log, "event=image-service tls_policy=tls1.2-only setup_result=%d\n", (int)result);
        fclose(log);
    }
    return result;
}

CURLcode vp_vita_enable_tls_trace(CURL *curl, VpTlsTrace *trace) {
    CURLcode result = curl_easy_setopt(curl, CURLOPT_DEBUGFUNCTION, tls_debug);
    if (result == CURLE_OK) result = curl_easy_setopt(curl, CURLOPT_DEBUGDATA, (void *)trace);
    /* Without the callback, VERBOSE would expose raw headers and credentials. */
    if (result == CURLE_OK) result = curl_easy_setopt(curl, CURLOPT_VERBOSE, 1L);
    return result;
}

void vp_vita_log_tls_transport(long socket_error, int info_result, int trace_result) {
    FILE *log;
    (void)sceIoMkdir("ux0:data", 0777);
    (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
    log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log == NULL) return;
    (void)fprintf(log, "event=image-service os_errno=%ld os_errno_result=%d trace_result=%d\n",
                  socket_error, info_result, trace_result);
    fclose(log);
}

static bool valid_pair_code(const char *code) {
    const char *cursor;
    if (code == NULL || code[0] == '\0') return false;
    for (cursor = code; *cursor != '\0'; cursor++) {
        if (!isalnum((unsigned char)*cursor) && *cursor != '-') return false;
    }
    return true;
}

static size_t response_write(char *data, size_t size, size_t count, void *context) {
    ResponseBuffer *buffer = context;
    size_t bytes = size * count;
    if (bytes == 0) return 0;
    if (buffer->used + bytes + 1 > buffer->capacity) {
        /* Returning a short count makes libcurl report CURLE_WRITE_ERROR, whose text talks
         * about writing to disk. Flag the real cause so the UI does not blame the network. */
        buffer->truncated = true;
        return 0;
    }
    memcpy(buffer->buffer + buffer->used, data, bytes);
    buffer->used += bytes;
    buffer->buffer[buffer->used] = '\0';
    return bytes;
}

static size_t file_write(char *data, size_t size, size_t count, void *context) {
    DownloadFile *file = context;
    size_t bytes = size * count;
    size_t written = 0;
    while (written < bytes) {
        int result = sceIoWrite(file->fd, data + written, bytes - written);
        if (result <= 0) return written;
        written += (size_t)result;
    }
    return bytes;
}

static size_t limited_file_write(char *data, size_t size, size_t count, void *context) {
    LimitedDownloadFile *file = context;
    size_t bytes = size * count;
    if (bytes > file->limit - file->used) {
        file->exceeded = true;
        return 0;
    }
    if (file_write(data, size, count, &(DownloadFile){file->fd}) != bytes) return 0;
    file->used += bytes;
    return bytes;
}

static size_t file_read(char *data, size_t size, size_t count, void *context) {
    DownloadFile *file = context;
    int result;
    size_t requested = size * count;
    if (requested == 0) return 0;
    result = sceIoRead(file->fd, data, requested);
    return result > 0 ? (size_t)result : 0;
}

/* Best effort: a smaller kernel buffer still downloads, just more slowly. */
static int transfer_socket_options(void *userdata, curl_socket_t fd, curlsocktype purpose) {
    int receive_buffer = VP_TRANSFER_BUFFER_SIZE;
    (void)userdata;
    (void)purpose;
    (void)setsockopt((int)fd, SOL_SOCKET, SO_RCVBUF, &receive_buffer,
                     sizeof(receive_buffer));
    return CURL_SOCKOPT_OK;
}

static int transfer_progress(void *context, curl_off_t total, curl_off_t downloaded,
                             curl_off_t upload_total, curl_off_t uploaded) {
    TransferProgress *progress = context;
    uint64_t now;
    (void)upload_total;
    (void)uploaded;
    if (progress == NULL || progress->callback == NULL) return 0;
    now = (uint64_t)sceKernelGetSystemTimeWide();
    if (!progress->reported ||
        now - progress->last_report_us >= VP_TRANSFER_PROGRESS_INTERVAL_US) {
        progress->reported = true;
        progress->last_report_us = now;
        return progress->callback(downloaded > 0 ? (unsigned long long)downloaded : 0,
                                  total > 0 ? (unsigned long long)total : 0,
                                  progress->context) ? 1 : 0;
    }
    return 0;
}

static bool has_unsafe_path(const char *path) {
    const char *cursor;
    if (path == NULL || path[0] == '/' || strchr(path, '\\') != NULL) return true;
    for (cursor = path; *cursor != '\0'; cursor++) {
        if (cursor[0] == '.' && cursor[1] == '.' &&
            (cursor == path || cursor[-1] == '/') &&
            (cursor[2] == '\0' || cursor[2] == '/')) return true;
    }
    return false;
}

static bool make_parent_dirs(const char *path) {
    char buffer[512];
    char *cursor;
    if (strlen(path) >= sizeof(buffer)) return false;
    (void)snprintf(buffer, sizeof(buffer), "%s", path);
    for (cursor = buffer + 1; *cursor != '\0'; cursor++) {
        if (*cursor == '/') {
            *cursor = '\0';
            (void)sceIoMkdir(buffer, 0777);
            *cursor = '/';
        }
    }
    return true;
}

static bool extract_vpk(const char *vpk_path, const char *destination) {
    int error = 0;
    zip_t *archive = zip_open(vpk_path, ZIP_RDONLY, &error);
    zip_int64_t index;
    if (archive == NULL) return false;
    for (index = 0; index < zip_get_num_entries(archive, 0); index++) {
        const char *entry = zip_get_name(archive, (zip_uint64_t)index, 0);
        char output[512];
        zip_file_t *input;
        SceUID output_fd;
        if (entry == NULL || !*entry || strchr(entry, ':') || has_unsafe_path(entry) ||
            snprintf(output, sizeof(output), "%s/%s", destination, entry) >= (int)sizeof(output)) {
            zip_close(archive);
            return false;
        }
        if (entry[strlen(entry) - 1] == '/') {
            (void)sceIoMkdir(output, 0777);
            continue;
        }
        if (!make_parent_dirs(output)) {
            zip_close(archive);
            return false;
        }
        input = zip_fopen_index(archive, (zip_uint64_t)index, 0);
        output_fd = sceIoOpen(output, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
        if (input == NULL || output_fd < 0) {
            if (input != NULL) zip_fclose(input);
            zip_close(archive);
            return false;
        }
        for (;;) {
            zip_int64_t read_count = zip_fread(input, extract_block, sizeof(extract_block));
            size_t offset = 0;
            if (read_count < 0) {
                zip_fclose(input);
                sceIoClose(output_fd);
                zip_close(archive);
                return false;
            }
            if (read_count == 0) break;
            while (offset < (size_t)read_count) {
                int write_count = sceIoWrite(output_fd, extract_block + offset, (size_t)read_count - offset);
                if (write_count <= 0) {
                    zip_fclose(input);
                    sceIoClose(output_fd);
                    zip_close(archive);
                    return false;
                }
                offset += (size_t)write_count;
            }
        }
        int input_result = zip_fclose(input);
        if (sceIoClose(output_fd) < 0 || input_result != 0) {
            zip_close(archive);
            return false;
        }
    }
    zip_close(archive);
    return true;
}

#define VP_PSP_ARCHIVE_MAX_SIZE (2ULL * 1024ULL * 1024ULL * 1024ULL)

static bool psp_archive_extension(const char *entry, char *extension, size_t capacity) {
    const char *name;
    const char *cursor;
    const char *dot = NULL;
    const char *end;
    size_t length;
    size_t index;
    if (entry == NULL || extension == NULL || capacity < 4) return false;
    name = entry;
    for (cursor = entry; *cursor != '\0'; cursor++) {
        if (*cursor == '/' || *cursor == '\\') name = cursor + 1;
        if (*cursor < 0x20 || *cursor == ':') return false;
    }
    end = name + strlen(name);
    for (cursor = name; cursor < end; cursor++) if (*cursor == '.') dot = cursor;
    if (dot == NULL || dot + 1 >= end) return false;
    length = (size_t)(end - (dot + 1));
    if (length != 3 || length + 1 > capacity) return false;
    for (index = 0; index < length; index++) {
        unsigned char value = (unsigned char)dot[1 + index];
        if (!isalnum(value)) return false;
        extension[index] = (char)tolower(value);
    }
    extension[length] = '\0';
    return strcmp(extension, "iso") == 0 || strcmp(extension, "cso") == 0;
}

bool vp_vita_extract_psp_archive(const VpItem *item, const char *archive_path,
                                 const char *psp_root, char *resolved,
                                 size_t resolved_capacity) {
    int error = 0;
    zip_t *archive;
    zip_int64_t count;
    zip_int64_t selected = -1;
    zip_file_t *input = NULL;
    SceUID output_fd = -1;
    char selected_extension[8] = "";
    char final_path[VP_PATH];
    char partial_path[VP_PATH + 8];
    zip_stat_t info;

    vp_vita_set_error(NULL);
    if (item == NULL || archive_path == NULL || psp_root == NULL ||
        resolved == NULL || resolved_capacity == 0) {
        vp_vita_set_error("No se pudo preparar la extraccion PSP");
        return false;
    }
    archive = zip_open(archive_path, ZIP_RDONLY, &error);
    if (archive == NULL) {
        vp_vita_set_error("No se pudo abrir el ZIP de la ROM PSP");
        return false;
    }
    count = zip_get_num_entries(archive, 0);
    if (count <= 0 || count > 128) {
        zip_close(archive);
        vp_vita_set_error("El ZIP de la ROM PSP tiene una cantidad de archivos invalida");
        return false;
    }
    for (zip_int64_t index = 0; index < count; index++) {
        const char *entry = zip_get_name(archive, (zip_uint64_t)index, 0);
        char extension[8];
        if (entry == NULL || entry[0] == '\0' || has_unsafe_path(entry) ||
            strncmp(entry, "__MACOSX/", 9) == 0 || entry[0] == '.') continue;
        if (entry[strlen(entry) - 1] == '/') continue;
        if (!psp_archive_extension(entry, extension, sizeof(extension))) continue;
        if (zip_stat_index(archive, (zip_uint64_t)index, 0, &info) == 0 &&
            info.size > VP_PSP_ARCHIVE_MAX_SIZE) {
            zip_close(archive);
            vp_vita_set_error("La imagen PSP del ZIP es demasiado grande");
            return false;
        }
        if (selected >= 0) {
            zip_close(archive);
            vp_vita_set_error("El ZIP contiene mas de una imagen ISO/CSO");
            return false;
        }
        selected = index;
        (void)snprintf(selected_extension, sizeof(selected_extension), "%s", extension);
    }
    if (selected < 0) {
        zip_close(archive);
        vp_vita_set_error("El ZIP no contiene una imagen ISO/CSO");
        return false;
    }
    if (!vp_item_psp_image_path(item, psp_root, selected_extension,
                                final_path, sizeof(final_path)) ||
        snprintf(partial_path, sizeof(partial_path), "%s.part", final_path) >=
            (int)sizeof(partial_path)) {
        zip_close(archive);
        vp_vita_set_error("No se pudo preparar la ruta de extraccion PSP");
        return false;
    }
    if (!make_parent_dirs(partial_path)) {
        zip_close(archive);
        vp_vita_set_error("No se pudo crear el directorio ISO de PSP");
        return false;
    }
    input = zip_fopen_index(archive, (zip_uint64_t)selected, 0);
    output_fd = sceIoOpen(partial_path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (input == NULL || output_fd < 0) {
        if (input != NULL) (void)zip_fclose(input);
        if (output_fd >= 0) (void)sceIoClose(output_fd);
        zip_close(archive);
        (void)sceIoRemove(partial_path);
        vp_vita_set_error("No se pudo iniciar la extraccion PSP");
        return false;
    }
    for (;;) {
        zip_int64_t read_count = zip_fread(input, extract_block, sizeof(extract_block));
        size_t offset = 0;
        if (read_count < 0) {
            (void)zip_fclose(input);
            (void)sceIoClose(output_fd);
            zip_close(archive);
            (void)sceIoRemove(partial_path);
            vp_vita_set_error("Falló la lectura del ZIP PSP");
            return false;
        }
        if (read_count == 0) break;
        while (offset < (size_t)read_count) {
            int write_count = sceIoWrite(output_fd, extract_block + offset,
                                         (size_t)read_count - offset);
            if (write_count <= 0) {
                (void)zip_fclose(input);
                (void)sceIoClose(output_fd);
                zip_close(archive);
                (void)sceIoRemove(partial_path);
                vp_vita_set_error("No se pudo escribir la imagen PSP extraida");
                return false;
            }
            offset += (size_t)write_count;
        }
    }
    if (zip_fclose(input) != 0 || sceIoClose(output_fd) < 0) {
        zip_close(archive);
        (void)sceIoRemove(partial_path);
        vp_vita_set_error("No se pudo cerrar la imagen PSP extraida");
        return false;
    }
    zip_close(archive);
    (void)sceIoRemove(final_path);
    if (sceIoRename(partial_path, final_path) < 0) {
        (void)sceIoRemove(partial_path);
        vp_vita_set_error("No se pudo instalar la imagen PSP extraida");
        return false;
    }
    (void)sceIoRemove(archive_path);
    (void)snprintf(resolved, resolved_capacity, "%s", final_path);
    return true;
}

static bool path_exists(const char *path) {
    SceIoStat stat;
    return path != NULL && sceIoGetstat(path, &stat) >= 0;
}

static bool path_file_size(const char *path, uint64_t *size) {
    SceIoStat stat;
    if (path == NULL || size == NULL) return false;
    if (sceIoGetstat(path, &stat) < 0) return false;
    *size = (uint64_t)stat.st_size;
    return true;
}

bool vp_vita_path_exists(const char *path) {
    return path_exists(path);
}

bool vp_vita_app_installed(const char *titleid) {
    char eboot[VP_PATH];
    if (titleid == NULL || titleid[0] == '\0') return false;
    (void)snprintf(eboot, sizeof(eboot), "ux0:/app/%s/eboot.bin", titleid);
    return path_exists(eboot);
}

#define VP_NDS_ARCHIVE_MAX_SIZE (2ULL * 1024ULL * 1024ULL * 1024ULL)

static bool nds_archive_entry(const char *entry) {
    const char *name;
    const char *cursor;
    const char *dot = NULL;
    const char *end;
    size_t length;
    size_t index;

    if (entry == NULL) return false;
    name = entry;
    for (cursor = entry; *cursor != '\0'; cursor++) {
        if (*cursor == '/' || *cursor == '\\') name = cursor + 1;
        if (*cursor < 0x20 || *cursor == ':') return false;
    }
    end = name + strlen(name);
    for (cursor = name; cursor < end; cursor++) if (*cursor == '.') dot = cursor;
    if (dot == NULL || dot + 1 >= end) return false;
    length = (size_t)(end - (dot + 1));
    if (length != 3) return false;
    for (index = 0; index < length; index++)
        if (tolower((unsigned char)dot[1 + index]) != "nds"[index]) return false;
    return true;
}

bool vp_vita_extract_nds_archive(const VpItem *item, const char *archive_path,
                                 const char *nds_root, char *resolved,
                                 size_t resolved_capacity) {
    int error = 0;
    zip_t *archive;
    zip_int64_t count;
    zip_int64_t selected = -1;
    zip_file_t *input = NULL;
    SceUID output_fd = -1;
    char final_path[VP_PATH];
    char partial_path[VP_PATH + 8];
    zip_stat_t info;

    vp_vita_set_error(NULL);
    if (item == NULL || archive_path == NULL || nds_root == NULL ||
        resolved == NULL || resolved_capacity == 0) {
        vp_vita_set_error("No se pudo preparar la extraccion NDS");
        return false;
    }
    archive = zip_open(archive_path, ZIP_RDONLY, &error);
    if (archive == NULL) {
        vp_vita_set_error("No se pudo abrir el ZIP de la ROM NDS");
        return false;
    }
    count = zip_get_num_entries(archive, 0);
    if (count <= 0 || count > 128) {
        zip_close(archive);
        vp_vita_set_error("El ZIP de la ROM NDS tiene una cantidad de archivos invalida");
        return false;
    }
    for (zip_int64_t index = 0; index < count; index++) {
        const char *entry = zip_get_name(archive, (zip_uint64_t)index, 0);
        if (entry == NULL || entry[0] == '\0' || has_unsafe_path(entry) ||
            strncmp(entry, "__MACOSX/", 9) == 0 || entry[0] == '.') continue;
        if (entry[strlen(entry) - 1] == '/') continue;
        if (!nds_archive_entry(entry)) continue;
        if (zip_stat_index(archive, (zip_uint64_t)index, 0, &info) == 0 &&
            info.size > VP_NDS_ARCHIVE_MAX_SIZE) {
            zip_close(archive);
            vp_vita_set_error("La ROM NDS del ZIP es demasiado grande");
            return false;
        }
        if (selected >= 0) {
            zip_close(archive);
            vp_vita_set_error("El ZIP contiene mas de una ROM NDS");
            return false;
        }
        selected = index;
    }
    if (selected < 0) {
        zip_close(archive);
        vp_vita_set_error("El ZIP no contiene una ROM NDS");
        return false;
    }
    if (!vp_item_nds_rom_path(item, nds_root, "nds", final_path, sizeof(final_path)) ||
        snprintf(partial_path, sizeof(partial_path), "%s.part", final_path) >=
            (int)sizeof(partial_path)) {
        zip_close(archive);
        vp_vita_set_error("No se pudo preparar la ruta de extraccion NDS");
        return false;
    }
    if (!make_parent_dirs(partial_path)) {
        zip_close(archive);
        vp_vita_set_error("No se pudo crear el directorio de ROMs NDS");
        return false;
    }
    input = zip_fopen_index(archive, (zip_uint64_t)selected, 0);
    output_fd = sceIoOpen(partial_path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (input == NULL || output_fd < 0) {
        if (input != NULL) (void)zip_fclose(input);
        if (output_fd >= 0) (void)sceIoClose(output_fd);
        zip_close(archive);
        (void)sceIoRemove(partial_path);
        vp_vita_set_error("No se pudo iniciar la extraccion NDS");
        return false;
    }
    for (;;) {
        zip_int64_t read_count = zip_fread(input, extract_block, sizeof(extract_block));
        size_t offset = 0;
        if (read_count < 0) {
            (void)zip_fclose(input);
            (void)sceIoClose(output_fd);
            zip_close(archive);
            (void)sceIoRemove(partial_path);
            vp_vita_set_error("Falló la lectura del ZIP NDS");
            return false;
        }
        if (read_count == 0) break;
        while (offset < (size_t)read_count) {
            int write_count = sceIoWrite(output_fd, extract_block + offset,
                                         (size_t)read_count - offset);
            if (write_count <= 0) {
                (void)zip_fclose(input);
                (void)sceIoClose(output_fd);
                zip_close(archive);
                (void)sceIoRemove(partial_path);
                vp_vita_set_error("No se pudo escribir la ROM NDS extraida");
                return false;
            }
            offset += (size_t)write_count;
        }
    }
    if (zip_fclose(input) != 0 || sceIoClose(output_fd) < 0) {
        zip_close(archive);
        (void)sceIoRemove(partial_path);
        vp_vita_set_error("No se pudo cerrar la ROM NDS extraida");
        return false;
    }
    zip_close(archive);
    (void)sceIoRemove(final_path);
    if (sceIoRename(partial_path, final_path) < 0) {
        (void)sceIoRemove(partial_path);
        vp_vita_set_error("No se pudo instalar la ROM NDS extraida");
        return false;
    }
    (void)sceIoRemove(archive_path);
    (void)snprintf(resolved, resolved_capacity, "%s", final_path);
    return true;
}

static bool copy_whole_file_with_status(const char *source, const char *destination, int *failure_code) {
    SceUID input = -1;
    SceUID output = -1;
    int read_count;
    int code = 0;
    bool ok = false;

    if (failure_code != NULL) *failure_code = 0;
    input = sceIoOpen(source, SCE_O_RDONLY, 0);
    if (input < 0) {
        code = (int)input;
        goto cleanup;
    }
    if (!make_parent_dirs(destination)) {
        code = -1;
        goto cleanup;
    }
    output = sceIoOpen(destination, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (output < 0) {
        code = (int)output;
        goto cleanup;
    }
    ok = true;
    for (;;) {
        size_t offset = 0;
        read_count = sceIoRead(input, extract_block, sizeof(extract_block));
        if (read_count < 0) {
            code = read_count;
            ok = false;
            break;
        }
        if (read_count == 0) break;
        while (offset < (size_t)read_count) {
            int write_count = sceIoWrite(output, extract_block + offset,
                                         (size_t)read_count - offset);
            if (write_count <= 0) {
                code = write_count;
                ok = false;
                break;
            }
            offset += (size_t)write_count;
        }
        if (!ok) break;
    }
cleanup:
    if (input >= 0 && sceIoClose(input) < 0 && ok) {
        code = -2;
        ok = false;
    }
    if (output >= 0 && sceIoClose(output) < 0 && ok) {
        code = -3;
        ok = false;
    }
    if (!ok) {
        if (failure_code != NULL) *failure_code = code != 0 ? code : -1;
        (void)sceIoRemove(destination);
    }
    return ok;
}

static bool same_file_bytes(const char *left, const char *right) {
    SceUID left_fd;
    SceUID right_fd;
    uint64_t left_size;
    uint64_t right_size;
    bool same = true;
    if (!path_file_size(left, &left_size) || !path_file_size(right, &right_size) ||
        left_size != right_size) return false;
    left_fd = sceIoOpen(left, SCE_O_RDONLY, 0);
    right_fd = sceIoOpen(right, SCE_O_RDONLY, 0);
    if (left_fd < 0 || right_fd < 0) {
        if (left_fd >= 0) (void)sceIoClose(left_fd);
        if (right_fd >= 0) (void)sceIoClose(right_fd);
        return false;
    }
    for (;;) {
        int left_count = sceIoRead(left_fd, extract_block, sizeof(extract_block));
        int right_count;
        if (left_count <= 0) break;
        right_count = sceIoRead(right_fd, extract_block, sizeof(extract_block));
        if (left_count != right_count || memcmp(extract_block, extract_block + left_count,
                                                (size_t)left_count) != 0) {
            same = false;
            break;
        }
    }
    if (sceIoRead(right_fd, extract_block, 1) > 0) same = false;
    (void)sceIoClose(left_fd);
    (void)sceIoClose(right_fd);
    return same;
}

static bool read_text_file(const char *path, char *buffer, size_t capacity) {
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    int count;
    size_t used = 0;
    if (fd < 0) {
        buffer[0] = '\0';
        return false;
    }
    count = sceIoRead(fd, buffer, capacity - 1);
    (void)sceIoClose(fd);
    if (count < 0) {
        buffer[0] = '\0';
        return false;
    }
    used = (size_t)count;
    while (used > 0 && (buffer[used - 1] == '\n' || buffer[used - 1] == '\r')) used--;
    buffer[used] = '\0';
    return true;
}

typedef enum {
    VP_PSP_LIST_CLASSIC = 0,
    VP_PSP_LIST_EPI
} VpPspPluginListFormat;

static bool line_mentions_plugin(const char *line, size_t length) {
    char buffer[512];
    size_t copy = length < sizeof(buffer) - 1 ? length : sizeof(buffer) - 1;
    (void)memcpy(buffer, line, copy);
    buffer[copy] = '\0';
    return strstr(buffer, "vitashelf.prx") != NULL ||
           strstr(buffer, VP_PSP_PLUGIN_LEGACY_NAME) != NULL;
}

static bool line_enables_plugin(const char *line, size_t length) {
    char buffer[512];
    size_t copy = length < sizeof(buffer) - 1 ? length : sizeof(buffer) - 1;
    (void)memcpy(buffer, line, copy);
    buffer[copy] = '\0';
    if (strstr(buffer, "vitashelf.prx") == NULL) return false;
    return strstr(buffer, " 1") != NULL || strstr(buffer, ", on") != NULL ||
           strstr(buffer, ", enabled") != NULL || strstr(buffer, ", true") != NULL;
}

static bool write_plugin_enable_file(const char *path, VpPspPluginListFormat format) {
    enum { CURRENT_SIZE = 8192, NEXT_SIZE = 9216 };
    char *current = (char *)malloc(CURRENT_SIZE);
    char *next = (char *)malloc(NEXT_SIZE);
    char temp[VP_PATH + 8];
    const char *cursor;
    const char *enable_line;
    size_t line_length;
    size_t used = 0;
    bool found = false;
    bool ok = false;
    SceUID fd;

    if (current == NULL || next == NULL) goto cleanup;
    enable_line = format == VP_PSP_LIST_EPI ? VP_PSP_PLUGIN_LINE_EPI
                                            : VP_PSP_PLUGIN_LINE_CLASSIC;
    line_length = strlen(enable_line);
    (void)read_text_file(path, current, CURRENT_SIZE);
    cursor = current;
    while (*cursor != '\0') {
        const char *end = strchr(cursor, '\n');
        size_t length = end != NULL ? (size_t)(end - cursor) : strlen(cursor);
        if (line_mentions_plugin(cursor, length)) {
            if (!found) {
                if (used + line_length + 1 >= NEXT_SIZE) goto cleanup;
                used += (size_t)snprintf(next + used, NEXT_SIZE - used, "%s\n", enable_line);
                found = true;
            }
        } else {
            if (used + length + 2 > NEXT_SIZE) goto cleanup;
            (void)memcpy(next + used, cursor, length);
            used += length;
            next[used++] = '\n';
        }
        if (end == NULL) break;
        cursor = end + 1;
    }
    if (!found) {
        if (used + line_length + 1 >= NEXT_SIZE) goto cleanup;
        used += (size_t)snprintf(next + used, NEXT_SIZE - used, "%s\n", enable_line);
    }
    next[used] = '\0';
    if (snprintf(temp, sizeof(temp), "%s.part", path) >= (int)sizeof(temp) ||
        !make_parent_dirs(temp)) goto cleanup;
    fd = sceIoOpen(temp, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) goto cleanup;
    ok = sceIoWrite(fd, next, used) == (int)used;
    if (sceIoClose(fd) < 0) ok = false;
    if (!ok) {
        (void)sceIoRemove(temp);
        goto cleanup;
    }
    (void)sceIoRemove(path);
    if (sceIoRename(temp, path) < 0) {
        (void)sceIoRemove(temp);
        goto cleanup;
    }
    ok = true;

cleanup:
    free(current);
    free(next);
    return ok;
}

static bool plugin_file_enabled(const char *path) {
    char contents[8192];
    const char *cursor;
    if (!read_text_file(path, contents, sizeof(contents))) return false;
    cursor = contents;
    while (*cursor != '\0') {
        const char *end = strchr(cursor, '\n');
        size_t length = end != NULL ? (size_t)(end - cursor) : strlen(cursor);
        if (line_enables_plugin(cursor, length)) return true;
        if (end == NULL) break;
        cursor = end + 1;
    }
    return false;
}

bool vp_vita_psp_runtime_status(bool *adrenaline_installed, bool *plugin_installed,
                                bool *plugin_enabled) {
    if (adrenaline_installed != NULL) *adrenaline_installed = path_exists(VP_ADRENALINE_EBOOT);
    if (plugin_installed != NULL) *plugin_installed = path_exists(VP_PSP_PLUGIN_TARGET);
    if (plugin_enabled != NULL) {
        *plugin_enabled = plugin_file_enabled(VP_PSP_VSH_PLUGINS) ||
                          plugin_file_enabled(VP_PSP_EPI_PLUGINS) ||
                          plugin_file_enabled(VP_PSP_SE_PLUGINS);
    }
    return true;
}

static void ensure_psp_plugin_dirs(void) {
    int code = 0;
    if (!path_exists(VP_PSP_SE_ROOT)) code = sceIoMkdir(VP_PSP_SE_ROOT, 0777);
    record_psp_plugin_event("mkdir-pspemu-seplugins", code);
}

bool vp_vita_psp_plugin_install(void) {
    uint64_t source_size;
    uint64_t target_size;
    int copy_code = 0;
    vp_vita_set_error(NULL);
    if (!path_file_size(VP_PSP_PLUGIN_SOURCE, &source_size)) {
        record_psp_plugin_event("source-stat", -1);
        vp_vita_set_error("No se encontro el complemento PSP incluido en VitaShelf");
        return false;
    }
    if (!path_file_size(VP_PSP_PLUGIN_TARGET, &target_size) || source_size != target_size ||
        !same_file_bytes(VP_PSP_PLUGIN_SOURCE, VP_PSP_PLUGIN_TARGET)) {
        ensure_psp_plugin_dirs();
        if (path_exists(VP_PSP_PLUGIN_TARGET)) {
            int remove_code = sceIoRemove(VP_PSP_PLUGIN_TARGET);
            record_psp_plugin_event("remove-target", remove_code);
        }
        if (!copy_whole_file_with_status(VP_PSP_PLUGIN_SOURCE, VP_PSP_PLUGIN_TARGET,
                                         &copy_code)) {
            return psp_plugin_copy_failed("copy", copy_code);
        }
    }
    if (path_exists(VP_PSP_PLUGIN_LEGACY_TARGET)) {
        int legacy_code = sceIoRemove(VP_PSP_PLUGIN_LEGACY_TARGET);
        record_psp_plugin_event("remove-legacy-target", legacy_code);
    }
    if (!write_plugin_enable_file(VP_PSP_VSH_PLUGINS, VP_PSP_LIST_CLASSIC)) {
        vp_vita_set_error("No se pudo habilitar el complemento PSP en vsh.txt");
        return false;
    }
    if (path_exists(VP_PSP_EPI_PLUGINS)) {
        if (!write_plugin_enable_file(VP_PSP_EPI_PLUGINS, VP_PSP_LIST_EPI)) {
            vp_vita_set_error("No se pudo habilitar el complemento PSP en EPIplugins.txt");
            return false;
        }
    } else if (path_exists(VP_PSP_SE_PLUGINS)) {
        if (!write_plugin_enable_file(VP_PSP_SE_PLUGINS, VP_PSP_LIST_EPI)) {
            vp_vita_set_error("No se pudo habilitar el complemento PSP en plugins.txt");
            return false;
        }
    } else if (!write_plugin_enable_file(VP_PSP_SE_PLUGINS, VP_PSP_LIST_EPI)) {
        vp_vita_set_error("No se pudo crear la lista de complementos PSP");
        return false;
    }
    (void)sceIoRemove(VP_PSP_BOOT_REQUEST);
    return true;
}

static bool psp_request_name(const char *image_path, char *name, size_t capacity) {
    const char *prefix = "ux0:pspemu/ISO/";
    const char *file;
    const char *cursor;
    size_t length;
    if (image_path == NULL || strncmp(image_path, prefix, strlen(prefix)) != 0) return false;
    file = image_path + strlen(prefix);
    length = strlen(file);
    if (length == 0 || length >= capacity || strchr(file, '/') != NULL ||
        strstr(file, "..") != NULL) return false;
    for (cursor = file; *cursor != '\0'; cursor++) {
        if (*cursor < 0x20 || *cursor == ':' || *cursor == '\\') return false;
    }
    if (length < 4 || (strcasecmp(file + length - 4, ".iso") != 0 &&
                       strcasecmp(file + length - 4, ".cso") != 0)) return false;
    (void)snprintf(name, capacity, "%s", file);
    return true;
}

static bool psp_boot_request_stale(void) {
    char contents[256];
    char *end = NULL;
    unsigned long long written;
    SceRtcTick now;
    if (!read_text_file(VP_PSP_BOOT_REQUEST, contents, sizeof(contents))) return true;
    written = strtoull(contents, &end, 10);
    if (end == contents || sceRtcGetCurrentTick(&now) < 0) return true;
    return now.tick > written && now.tick - written > 30000000ULL;
}

bool vp_vita_write_psp_boot_request(const char *image_path) {
    char name[240];
    char contents[768];
    char temp[VP_PATH + 8];
    SceRtcTick now;
    SceUID fd;
    int written;
    bool ok = true;
    vp_vita_set_error(NULL);
    if (!psp_request_name(image_path, name, sizeof(name))) {
        vp_vita_set_error("La ruta ISO/CSO de PSP no es valida para Adrenaline");
        return false;
    }
    if (sceRtcGetCurrentTick(&now) < 0) {
        vp_vita_set_error("No se pudo leer el reloj de PS Vita");
        return false;
    }
    if (path_exists(VP_PSP_BOOT_REQUEST) && !psp_boot_request_stale()) {
        (void)sceIoRemove(VP_PSP_BOOT_REQUEST);
    }
    if (!make_parent_dirs(VP_PSP_BOOT_REQUEST) ||
        snprintf(temp, sizeof(temp), "%s.part", VP_PSP_BOOT_REQUEST) >= (int)sizeof(temp)) {
        vp_vita_set_error("No se pudo preparar la solicitud de arranque PSP");
        return false;
    }
    written = snprintf(contents, sizeof(contents), "%llu\niso\nms0:/ISO/%s\nEBOOT.BIN\n-\n",
                       (unsigned long long)now.tick, name);
    if (written <= 0 || (size_t)written >= sizeof(contents)) {
        vp_vita_set_error("No se pudo formar la solicitud de arranque PSP");
        return false;
    }
    fd = sceIoOpen(temp, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) {
        vp_vita_set_error("No se pudo crear la solicitud de arranque PSP");
        return false;
    }
    if (sceIoWrite(fd, contents, (size_t)written) != written) ok = false;
    if (sceIoClose(fd) < 0) ok = false;
    if (!ok) {
        (void)sceIoRemove(temp);
        vp_vita_set_error("No se pudo escribir la solicitud de arranque PSP");
        return false;
    }
    (void)sceIoRemove(VP_PSP_BOOT_REQUEST);
    if (sceIoRename(temp, VP_PSP_BOOT_REQUEST) < 0) {
        (void)sceIoRemove(temp);
        vp_vita_set_error("No se pudo publicar la solicitud de arranque PSP");
        return false;
    }
    return true;
}

/* Run only while the regular install worker is idle: extraction shares its scratch buffer. */
bool vp_stage_companion(void) {
    /* Content Manager imports use separate application and LiveArea trees. */
    static const struct { const char *source, *target; } files[] = {
        {"app0:updater.self", UPDATE_IMPORT "/app/" UPDATE_HELPER_ID "/eboot.bin"},
        {"app0:updater.sfo", UPDATE_IMPORT "/app/" UPDATE_HELPER_ID "/sce_sys/param.sfo"},
        {"app0:updater.sfo", UPDATE_IMPORT "/appmeta/" UPDATE_HELPER_ID "/param.sfo"},
        {"app0:sce_sys/icon0.png", UPDATE_IMPORT "/app/" UPDATE_HELPER_ID "/sce_sys/icon0.png"},
        {"app0:sce_sys/icon0.png", UPDATE_IMPORT "/appmeta/" UPDATE_HELPER_ID "/icon0.png"}
    };
    int rc = sceIoMkdir(UPDATE_IMPORT, 0777);
    if (rc < 0) {
        update_log("companion: mkdir rc=%#x", (unsigned)rc);
        return false;
    }
    for (size_t i = 0; i < sizeof(files)/sizeof(files[0]); i++) {
        if (!copy_whole_file_with_status(files[i].source, files[i].target, &rc)) {
            update_log("companion: copy %s rc=%#x", files[i].target, (unsigned)rc);
            return false;
        }
    }
    return true;
}

bool vp_stage_update(void) {
    const char *source = "ux0:app/VSHELF001/sce_sys/package/head.bin";
    const char *header = UPDATE_ROOT "/sce_sys/package/head.bin";
    int rc = sceIoMkdir(UPDATE_ROOT, 0777);
    if (rc < 0) {
        update_log("stage: mkdir failed rc=%#x", (unsigned)rc);
        return false;
    }
    if (!extract_vpk(UPDATE_VPK, UPDATE_ROOT)) {
        update_log("stage: extraction failed");
        return false;
    }
    SceIoStat info;
    rc = sceIoGetstat(source, &info);
    if (rc < 0 || info.st_size <= 0) {
        update_log("stage: missing or empty %s rc=%#x", source, (unsigned)rc);
        return false;
    }
    if (!copy_whole_file_with_status(source, header, &rc)) {
        update_log("stage: head.bin copy failed rc=%#x", (unsigned)rc);
        return false;
    }
    update_log("stage: extracted, copied head.bin bytes=%lld", (long long)info.st_size);
    return true;
}

static bool promote_vpk(const char *vpk_path) {
    int result;
    (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
    (void)sceIoMkdir("ux0:data/vitashelflauncher/staging", 0777);
    (void)sceIoMkdir(VP_STAGE_DIR, 0777);
    if (!extract_vpk(vpk_path, VP_STAGE_DIR)) return false;
    result = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
    if (result < 0) return false;
    result = scePromoterUtilityInit();
    if (result == 0) {
        result = scePromoterUtilityPromotePkg(VP_STAGE_DIR, 1);
        (void)scePromoterUtilityExit();
    }
    (void)sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
    return result == 0;
}

static long probe_http(const char *url, const char *bearer_token,
                        char *response, size_t response_capacity, bool diagnostics,
                        const VpRommConfig *config) {
    CURL *curl;
    struct curl_slist *headers = NULL;
    ResponseBuffer buffer;
    char authorization[VP_TEXT + 32];
    char error_detail[CURL_ERROR_SIZE] = {0};
    CURLcode errorbuffer_result;
    CURLcode trace_result = CURLE_OK;
    CURLcode tls_result = CURLE_OK;
    int rng_ready = -1;
    VpTlsTrace trace = { config != NULL && config->tls_debug, false };
    CURLcode result;
    long status = 0;
    if (url == NULL || response == NULL || response_capacity == 0 || !valid_bearer_token(bearer_token)) return false;
    response[0] = '\0';
    buffer.buffer = response;
    buffer.capacity = response_capacity;
    buffer.used = 0;
    buffer.truncated = false;
    curl = curl_easy_init();
    if (curl == NULL) {
        if (!diagnostics) vp_vita_log_image_event(VP_IMAGE_LOG_SERVICE_HTTP, CURLE_FAILED_INIT, 0, false);
        return false;
    }
    if (bearer_token != NULL && bearer_token[0] != '\0') {
        (void)snprintf(authorization, sizeof(authorization), "Authorization: Bearer %s", bearer_token);
        headers = curl_slist_append(headers, authorization);
        if (headers == NULL) {
            if (!diagnostics) vp_vita_log_image_event(VP_IMAGE_LOG_SERVICE_HTTP, CURLE_OUT_OF_MEMORY, 0, false);
            curl_easy_cleanup(curl);
            return false;
        }
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    errorbuffer_result = curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, error_detail);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, response_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buffer);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION,
                     bearer_token != NULL && bearer_token[0] != '\0' ? 0L : 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    if (!diagnostics) {
        trace_result = vp_vita_enable_tls_trace(curl, &trace);
        tls_result = vp_vita_configure_debug_tls_version(curl, config != NULL && config->tls12);
        rng_ready = RAND_status();
    }
    result = tls_result == CURLE_OK ? curl_easy_perform(curl) : tls_result;
    (void)curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    set_last_error(result, status, diagnostics?response:NULL, buffer.truncated);
    if (diagnostics) record_http_failure(url, result, status, response, buffer.truncated);
    else vp_vita_log_image_event(VP_IMAGE_LOG_SERVICE_HTTP, result, status, buffer.truncated);
    if (!diagnostics && result != CURLE_OK) {
        long socket_error = 0;
        CURLcode info_result = curl_easy_getinfo(curl, CURLINFO_OS_ERRNO, &socket_error);
        vp_vita_log_tls_details(error_detail, rng_ready, (int)errorbuffer_result);
        vp_vita_log_tls_transport(socket_error, (int)info_result, (int)trace_result);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return result == CURLE_OK && !buffer.truncated ? status : 0;
}

long vp_vita_probe_romm(const char *url, const char *bearer_token,
                        char *response, size_t capacity, void *context) {
    (void)context;
    return probe_http(url,bearer_token,response,capacity,true,NULL);
}

long vp_vita_probe_service(const char *url, const char *bearer_token,
                           char *response, size_t capacity, void *context) {
    return probe_http(url,bearer_token,response,capacity,false,context);
}

bool vp_vita_fetch(const char *url, const char *bearer_token,
                   char *response, size_t response_capacity, void *context) {
    long status = vp_vita_probe_romm(url, bearer_token, response, response_capacity, context);
    return status >= 200 && status < 300 && response[0] != '\0';
}

bool vp_vita_exchange_pair_code(const char *url, const char *code,
                                char *response, size_t response_capacity, void *context) {
    CURL *curl;
    struct curl_slist *headers = NULL;
    ResponseBuffer buffer;
    char payload[VP_TEXT + 16];
    CURLcode result;
    long status = 0;
    (void)context;
    if (url == NULL || response == NULL || response_capacity == 0 || !valid_pair_code(code)) return false;
    if (snprintf(payload, sizeof(payload), "{\"code\":\"%s\"}", code) >= (int)sizeof(payload)) return false;
    response[0] = '\0';
    buffer.buffer = response;
    buffer.capacity = response_capacity;
    buffer.used = 0;
    buffer.truncated = false;
    curl = curl_easy_init();
    if (curl == NULL) return false;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    if (headers == NULL) {
        curl_easy_cleanup(curl);
        return false;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, response_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buffer);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    result = curl_easy_perform(curl);
    (void)curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return result == CURLE_OK && status >= 200 && status < 300 && buffer.used > 0;
}

bool vp_vita_transfer(const char *url, const char *bearer_token, const char *destination,
                      VpTransferAction action, void *context) {
    return vp_vita_transfer_with_progress(url, bearer_token, destination, action, NULL, NULL,
                                          context);
}

bool vp_vita_transfer_with_progress(const char *url, const char *bearer_token,
                                    const char *destination, VpTransferAction action,
                                    VpTransferProgressFn progress_callback, void *progress_context,
                                    void *context) {
    CURL *curl;
    struct curl_slist *headers = NULL;
    DownloadFile file;
    CURLcode result;
    long status = 0;
    bool installed = true;
    bool downloaded;
    char authorization[VP_TEXT + 32];
    TransferProgress progress = {progress_callback, progress_context, 0, false};
    (void)context;
    if (url == NULL || destination == NULL || !valid_bearer_token(bearer_token) ||
        !make_parent_dirs(destination) || !vp_url_escape(url, transfer_url, sizeof(transfer_url)))
        return false;
    file.fd = sceIoOpen(destination, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (file.fd < 0) return false;
    curl = curl_easy_init();
    if (curl == NULL) {
        sceIoClose(file.fd);
        (void)sceIoRemove(destination);
        return false;
    }
    if (bearer_token != NULL && bearer_token[0] != '\0') {
        (void)snprintf(authorization, sizeof(authorization), "Authorization: Bearer %s", bearer_token);
        headers = curl_slist_append(headers, authorization);
        if (headers == NULL) {
            curl_easy_cleanup(curl);
            sceIoClose(file.fd);
            (void)sceIoRemove(destination);
            return false;
        }
    }
    curl_easy_setopt(curl, CURLOPT_URL, transfer_url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &file);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, (long)VP_TRANSFER_BUFFER_SIZE);
    curl_easy_setopt(curl, CURLOPT_SOCKOPTFUNCTION, transfer_socket_options);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION,
                     bearer_token != NULL && bearer_token[0] != '\0' ? 0L : 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    if (progress_callback != NULL) {
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, transfer_progress);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &progress);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    }
    result = curl_easy_perform(curl);
    (void)curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    sceIoClose(file.fd);
    downloaded = result == CURLE_OK && status >= 200 && status < 300;
    if (!downloaded) {
        set_last_error(result, status, NULL, false);
        record_http_failure(transfer_url, result, status, NULL, false);
        (void)sceIoRemove(destination);
        return false;
    }
    if (action == VP_TRANSFER_INSTALL_VPK) installed = promote_vpk(destination);
    return installed;
}

typedef VpBatchHttpResult TransformUploadResult;

typedef struct {
    unsigned long request;
    CURLcode errorbuffer_result;
    CURLcode trace_result;
    int rng_ready;
    bool source;
    char error_detail[CURL_ERROR_SIZE];
    bool timed;
    uint64_t started_us, first_body_us, read_us, write_us;
    DownloadFile *upload;
    LimitedDownloadFile *output;
} ImageTransferDiagnostics;

static size_t image_upload_read(char *data, size_t size, size_t count, void *context) {
    ImageTransferDiagnostics *d=context;
    uint64_t started=d->timed?sceKernelGetSystemTimeWide():0;
    size_t result=file_read(data,size,count,d->upload);
    if (d->timed) d->read_us+=sceKernelGetSystemTimeWide()-started;
    return result;
}

static size_t image_download_write(char *data, size_t size, size_t count, void *context) {
    ImageTransferDiagnostics *d=context;
    uint64_t started=d->timed?sceKernelGetSystemTimeWide():0;
    if (d->timed && size && count && !d->first_body_us) d->first_body_us=started;
    size_t result=limited_file_write(data,size,count,d->output);
    if (d->timed) d->write_us+=sceKernelGetSystemTimeWide()-started;
    return result;
}

/* Milestones are cumulative from perform(), not separate phase durations.
 * first_body_ms excludes informational headers such as 100 Continue. */
static void log_image_request_perf(CURL *curl, const ImageTransferDiagnostics *d,
                                   const VpRommConfig *config, CURLcode code, long status,
                                   const TransformUploadResult *server) {
    double dns=-1, tcp=-1, tls=-1, ready=-1, first=-1, total=-1;
    double upload_done=-1, body=-1, wait=-1, receive=-1;
    long connections=-1, redirects=-1;
    curl_off_t sent=-1, received=-1;
    FILE *log;
    if (!d->timed || !config || !config->http_debug) return;
    (void)curl_easy_getinfo(curl,CURLINFO_NAMELOOKUP_TIME,&dns);
    (void)curl_easy_getinfo(curl,CURLINFO_CONNECT_TIME,&tcp);
    (void)curl_easy_getinfo(curl,CURLINFO_APPCONNECT_TIME,&tls);
    (void)curl_easy_getinfo(curl,CURLINFO_PRETRANSFER_TIME,&ready);
    (void)curl_easy_getinfo(curl,CURLINFO_STARTTRANSFER_TIME,&first);
    (void)curl_easy_getinfo(curl,CURLINFO_TOTAL_TIME,&total);
    (void)curl_easy_getinfo(curl,CURLINFO_NUM_CONNECTS,&connections);
    (void)curl_easy_getinfo(curl,CURLINFO_REDIRECT_COUNT,&redirects);
    (void)curl_easy_getinfo(curl,CURLINFO_SIZE_UPLOAD_T,&sent);
    (void)curl_easy_getinfo(curl,CURLINFO_SIZE_DOWNLOAD_T,&received);
#if LIBCURL_VERSION_NUM >= 0x080a00
    curl_off_t last_sent=-1;
    if (curl_easy_getinfo(curl,CURLINFO_POSTTRANSFER_TIME_T,&last_sent)==CURLE_OK && last_sent>0)
        upload_done=(double)last_sent/1000000.0;
#endif
    if (d->first_body_us) body=(double)(d->first_body_us-d->started_us)/1000000.0;
    /* Redirected downloads and early error responses do not have this simple
     * upload/wait/download ordering. Unknown durations stay negative. */
    if (redirects==0 && code==CURLE_OK && status==200 && body>=0) {
        if (!d->source && upload_done>=ready && ready>=0 && body>=upload_done)
            wait=body-upload_done;
        if (total>=body) receive=total-body;
    }
    log=fopen("ux0:data/vitashelflauncher/network.log","a");
    if (!log) return;
    (void)fprintf(log,"event=http-perf stage=request-phases kind=%s request=%lu curl=%d http=%ld "
                  "new_connections=%ld redirects=%ld sent_bytes=%lld received_bytes=%lld "
                  "dns_done_ms=%.3f tcp_done_ms=%.3f tls_done_ms=%.3f ready_ms=%.3f "
                  "upload_done_ms=%.3f first_response_ms=%.3f first_body_ms=%.3f total_ms=%.3f "
                  "post_upload_wait_ms=%.3f receive_ms=%.3f read_io_ms=%.3f write_io_ms=%.3f "
                  "server_stage_ms=%.3f server_process_ms=%.3f\n",
                  d->source?"source":"transform",d->request,(int)code,status,connections,redirects,
                  (long long)sent,(long long)received,dns*1000,tcp*1000,tls*1000,ready*1000,
                  upload_done*1000,first*1000,body*1000,total*1000,wait*1000,receive*1000,
                  (double)d->read_us/1000,(double)d->write_us/1000,
                  server && server->server_timing_present?server->server_stage_ms:-1.0,
                  server && server->server_timing_present?server->server_process_ms:-1.0);
    fclose(log);
}

static void log_image_phase(const VpRommConfig *config, const char *phase,
                             uint64_t started, bool ok) {
    if (!config || !config->http_debug) return;
    uint64_t elapsed=sceKernelGetSystemTimeWide()-started;
    FILE *log=fopen("ux0:data/vitashelflauncher/network.log","a");
    if (!log) return;
    (void)fprintf(log,"event=http-perf stage=batch-phase phase=%s elapsed_ms=%.3f ok=%d\n",
                  phase,(double)elapsed/1000.0,ok?1:0);
    fclose(log);
}

/* Image transfer traces stay filtered even when raw health/auth tracing is enabled. */
static int image_transfer_tls_debug(CURL *curl, curl_infotype type, char *data,
                                    size_t size, void *context) {
    const ImageTransferDiagnostics *diagnostics = context;
    const char *label;
    char line[256];
    size_t length;
    unsigned long first_error = 0, last_error = 0;
    bool trust_failure;
    FILE *log;
    (void)curl;
    if (type != CURLINFO_TEXT || data == NULL || size == 0 || diagnostics == NULL) return 0;
    length = size < sizeof(line) - 1U ? size : sizeof(line) - 1U;
    memcpy(line, data, length);
    line[length] = '\0';
    label = tls_error_reason(line);
    if (!strcmp(label, "unavailable")) {
        if (strstr(line, "CAfile:") != NULL)
            label = strstr(line, "vs0:data/external/cert/CA_LIST.cer") != NULL ?
                    "ca-file-vita-system" : "ca-file-other";
        else if (strstr(line, "CApath:") != NULL) label = "ca-directory";
        else if (strstr(line, "no trust anchors configured") != NULL) label = "trust-store-empty";
        else if (strstr(line, "SSL certificate verified") != NULL) label = "certificate-verified";
        else if (strstr(line, "error:") != NULL) label = "openssl-error";
        else return 0;
    }
    trust_failure = !strcmp(label, "error adding trust anchors");
    if (trust_failure) {
        /* Curl pops these errors after this callback. Peek before any logging;
         * never consume or clear the queue used by its TLS implementation. */
        first_error = ERR_peek_error();
        last_error = ERR_peek_last_error();
    }
    log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log != NULL) {
        (void)fprintf(log, "event=image-service stage=%s-trace request=%lu tls_trace=%s\n",
                      diagnostics->source ? "source" : "transform", diagnostics->request, label);
        if (trust_failure) {
            const char *first_reason = first_error != 0 ? ERR_reason_error_string(first_error) : NULL;
            const char *last_reason = last_error != 0 ? ERR_reason_error_string(last_error) : NULL;
            (void)fprintf(log, "event=image-service stage=%s-native-error request=%lu "
                          "openssl_first_error=%08lx openssl_last_error=%08lx "
                          "first_error_present=%d last_error_present=%d "
                          "first_reason=%.128s last_reason=%.128s\n",
                          diagnostics->source ? "source" : "transform", diagnostics->request,
                          first_error, last_error, first_error != 0 ? 1 : 0, last_error != 0 ? 1 : 0,
                          first_reason != NULL ? first_reason : "unavailable",
                          last_reason != NULL ? last_reason : "unavailable");
        }
        fclose(log);
    }
    if (!strcmp(label, "openssl-error"))
        vp_vita_log_tls_details(line, diagnostics->rng_ready, diagnostics->errorbuffer_result);
    return 0;
}

static void start_image_transfer_diagnostics(CURL *curl, ImageTransferDiagnostics *diagnostics,
                                             curl_off_t input_bytes, bool batch) {
    static unsigned long sequences[2];
    FILE *log;
    diagnostics->request = ++sequences[diagnostics->source ? 1U : 0U];
    diagnostics->rng_ready = RAND_status();
    diagnostics->errorbuffer_result = curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, diagnostics->error_detail);
    diagnostics->trace_result = curl_easy_setopt(curl, CURLOPT_DEBUGFUNCTION, image_transfer_tls_debug);
    if (diagnostics->trace_result == CURLE_OK)
        diagnostics->trace_result = curl_easy_setopt(curl, CURLOPT_DEBUGDATA, diagnostics);
    /* Never enable verbose output without our private-data-filtering callback. */
    if (diagnostics->trace_result == CURLE_OK)
        diagnostics->trace_result = curl_easy_setopt(curl, CURLOPT_VERBOSE, 1L);
    (void)sceIoMkdir("ux0:data", 0777);
    (void)sceIoMkdir("ux0:data/vitashelflauncher", 0777);
    log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log != NULL) {
        (void)fprintf(log, "event=image-service stage=%s-start request=%lu batch=%d input_bytes=%lld "
                      "trust=libcurl-default tls_policy=main-default shared_configured=%d "
                      "errorbuffer_result=%d trace_result=%d\n",
                      diagnostics->source ? "source" : "transform", diagnostics->request,
                      batch ? 1 : 0, (long long)input_bytes, http_connection_share != NULL ? 1 : 0,
                      (int)diagnostics->errorbuffer_result, (int)diagnostics->trace_result);
        fclose(log);
    }
}

static void log_image_transfer_diagnostics(CURL *curl, const ImageTransferDiagnostics *diagnostics,
                                           CURLcode code, long status, curl_off_t input_bytes,
                                           const LimitedDownloadFile *output) {
    char *cainfo = NULL, *capath = NULL;
    const char *default_cafile;
    long verify_result = -1, socket_error = -1;
    curl_off_t sent_bytes = -1;
    CURLcode verify_info = curl_easy_getinfo(curl, CURLINFO_SSL_VERIFYRESULT, &verify_result);
    CURLcode socket_info = curl_easy_getinfo(curl, CURLINFO_OS_ERRNO, &socket_error);
    CURLcode upload_info = curl_easy_getinfo(curl, CURLINFO_SIZE_UPLOAD_T, &sent_bytes);
    CURLcode cainfo_result = curl_easy_getinfo(curl, CURLINFO_CAINFO, &cainfo);
    CURLcode capath_result = curl_easy_getinfo(curl, CURLINFO_CAPATH, &capath);
    FILE *log = fopen("ux0:data/vitashelflauncher/network.log", "a");
    if (log == NULL) return;
    /* These queries describe built-in defaults, not proof of a loaded trust store. */
    default_cafile = cainfo_result != CURLE_OK ? "unavailable" : cainfo == NULL ? "unset" :
                     !strcmp(cainfo, "vs0:data/external/cert/CA_LIST.cer") ? "vita-system" : "other";
    (void)fprintf(log, "event=image-service stage=%s-result request=%lu curl=%d http=%ld "
                  "input_bytes=%lld sent_bytes=%lld upload_info_result=%d response_bytes=%lu exceeded=%d "
                  "verify_result=%ld verify_info_result=%d os_errno=%ld os_errno_result=%d "
                  "default_cafile=%s cainfo_result=%d default_capath_set=%d capath_result=%d "
                  "errorbuffer_result=%d trace_result=%d\n",
                  diagnostics->source ? "source" : "transform", diagnostics->request,
                  (int)code, status, (long long)input_bytes, (long long)sent_bytes,
                  (int)upload_info, (unsigned long)output->used, output->exceeded ? 1 : 0,
                  verify_result, (int)verify_info, socket_error, (int)socket_info,
                  default_cafile, (int)cainfo_result, capath != NULL ? 1 : 0, (int)capath_result,
                  (int)diagnostics->errorbuffer_result, (int)diagnostics->trace_result);
    fclose(log);
}

static void capture_transform_retry_after(const char *line, TransformUploadResult *result) {
    static const char prefix[] = "Retry-After:";
    const char *value;
    size_t length;
    if (result->retry_after[0] != '\0' ||
        strncasecmp(line, prefix, sizeof(prefix) - 1U) != 0) return;
    value = line + sizeof(prefix) - 1U;
    while (*value == ' ' || *value == '\t') value++;
    length = strcspn(value, "\r\n");
    if (length == 0 || length + 1U > sizeof(result->retry_after)) return;
    memcpy(result->retry_after, value, length);
    result->retry_after[length] = '\0';
}

static void capture_transform_server_timing(const char *line, TransformUploadResult *result) {
    double stage, process;
    int consumed=0;
    if (strncasecmp(line,"Server-Timing:",14)) return;
    /* Accept only our bounded numeric schema, never arbitrary header text. */
    if (sscanf(line+14," stage;dur=%lf, process;dur=%lf%n",&stage,&process,&consumed)!=2 ||
        !consumed || strspn(line+14+consumed,"\r\n")!=strlen(line+14+consumed) ||
        !(stage>=0 && stage<=180000 && process>=0 && process<=180000)) return;
    result->server_timing_present=true;
    result->server_stage_ms=stage;
    result->server_process_ms=process;
}

static size_t transform_header_write(char *data, size_t size, size_t count, void *context) {
    TransformUploadResult *result = context;
    size_t bytes = size * count;
    char line[128];
    if (bytes == 0) return 0;
    if (bytes < sizeof(line)) {
        memcpy(line, data, bytes);
        line[bytes] = '\0';
        capture_transform_retry_after(line, result);
        capture_transform_server_timing(line, result);
        if (!strncasecmp(line,"Content-Type:",13)) {
            const char *value=line+13;
            while (*value==' ' || *value=='\t') value++;
            size_t n=strcspn(value,"\r\n");
            if (n<sizeof(result->content_type)) {
                memcpy(result->content_type,value,n); result->content_type[n]=0;
            }
        }
    }
    return bytes;
}

static bool post_transform(const char *url, const SceIoStat *source_stat,
                           const char *authorization, const char *destination,
                           bool no_redirect, const VpRommConfig *config,
                           TransformUploadResult *result, const char *source_path,
                           const char *content_type, size_t output_limit) {
    CURL *curl = NULL;
    struct curl_slist *headers = NULL;
    DownloadFile upload = {-1};
    LimitedDownloadFile output = {-1,0,output_limit,false};
    char content_header[160];
    ImageTransferDiagnostics diagnostics = {.timed=config && config->http_debug,
                                             .upload=&upload,.output=&output};
    CURLcode code = CURLE_OK;
    double total_s = 0.0, connect_s = 0.0, appconnect_s = 0.0;
    bool uploaded = false;
    memset(result, 0, sizeof(*result));
    upload.fd = sceIoOpen(source_path, SCE_O_RDONLY, 0);
    output.fd = sceIoOpen(destination, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (upload.fd < 0 || output.fd < 0) goto finish;
    curl = vp_vita_easy_init_shared();
    if (curl == NULL) goto finish;
    if (snprintf(content_header,sizeof(content_header),"Content-Type: %s",content_type)>=(int)sizeof(content_header)) goto finish;
    headers = curl_slist_append(headers, content_header);
    if (headers == NULL) goto finish;
    if (authorization != NULL && authorization[0] != '\0') {
        struct curl_slist *next = curl_slist_append(headers, authorization);
        if (next == NULL) goto finish;
        headers = next;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_READFUNCTION, image_upload_read);
    curl_easy_setopt(curl, CURLOPT_READDATA, &diagnostics);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)source_stat->st_size);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, image_download_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &diagnostics);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, transform_header_write);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, result);
    if (no_redirect) curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    start_image_transfer_diagnostics(curl, &diagnostics, source_stat->st_size,
                                     strncmp(content_type, "multipart/form-data", 19U) == 0);
    diagnostics.started_us=diagnostics.timed?sceKernelGetSystemTimeWide():0;
    code = curl_easy_perform(curl);
    (void)curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result->status);
    log_image_transfer_diagnostics(curl, &diagnostics, code, result->status, source_stat->st_size, &output);
    log_image_request_perf(curl,&diagnostics,config,code,result->status,result);
    if (code != CURLE_OK)
        vp_vita_log_tls_details(diagnostics.error_detail, diagnostics.rng_ready, (int)diagnostics.errorbuffer_result);
    (void)curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME, &total_s);
    (void)curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME, &connect_s);
    (void)curl_easy_getinfo(curl, CURLINFO_APPCONNECT_TIME, &appconnect_s);
    log_http_perf(config, "transform", code, result->status, total_s, connect_s,
                  appconnect_s, (unsigned long long)source_stat->st_size);
    uploaded = code == CURLE_OK && result->status >= 200 && result->status < 300;
    if (!uploaded) {
        set_last_error(code, result->status, NULL, false);
    }

finish:
    if (headers != NULL) curl_slist_free_all(headers);
    if (curl != NULL) curl_easy_cleanup(curl);
    if (upload.fd >= 0) sceIoClose(upload.fd);
    if (output.fd >= 0) sceIoClose(output.fd);
    if (!uploaded) (void)sceIoRemove(destination);
    return uploaded;
}

static bool stage_image(const char *source_url, const char *bearer_token,
                         const char *destination, const VpRommConfig *config) {
    CURL *curl = NULL;
    struct curl_slist *headers = NULL;
    LimitedDownloadFile source = {-1, 0, VP_COVER_SOURCE_LIMIT, false};
    double total_s = 0.0, connect_s = 0.0, appconnect_s = 0.0;
    CURLcode result;
    long status = 0;
    bool downloaded = false;
    char authorization[VP_TEXT + 32];
    ImageTransferDiagnostics diagnostics = {.source=true,.timed=config && config->http_debug,
                                             .output=&source};
    if (source_url == NULL || destination == NULL ||
        !valid_bearer_token(bearer_token) ||
        !vp_url_escape(source_url, transfer_url, sizeof(transfer_url)) ||
        !make_parent_dirs(destination)) return false;

    source.fd = sceIoOpen(destination, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (source.fd < 0) return false;
    curl = vp_vita_easy_init_shared();
    if (curl == NULL) goto finish;
    if (bearer_token != NULL && bearer_token[0] != '\0') {
        (void)snprintf(authorization, sizeof(authorization), "Authorization: Bearer %s", bearer_token);
        headers = curl_slist_append(headers, authorization);
        if (headers == NULL) goto finish;
    }
    curl_easy_setopt(curl, CURLOPT_URL, transfer_url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, image_download_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &diagnostics);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION,
                     bearer_token != NULL && bearer_token[0] != '\0' ? 0L : 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    start_image_transfer_diagnostics(curl, &diagnostics, 0, false);
    diagnostics.started_us=diagnostics.timed?sceKernelGetSystemTimeWide():0;
    result = curl_easy_perform(curl);
    (void)curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    log_image_transfer_diagnostics(curl, &diagnostics, result, status, 0, &source);
    log_image_request_perf(curl,&diagnostics,config,result,status,NULL);
    if (result != CURLE_OK)
        vp_vita_log_tls_details(diagnostics.error_detail, diagnostics.rng_ready, (int)diagnostics.errorbuffer_result);
    (void)curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME, &total_s);
    (void)curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME, &connect_s);
    (void)curl_easy_getinfo(curl, CURLINFO_APPCONNECT_TIME, &appconnect_s);
    log_http_perf(config, "source", result, status, total_s, connect_s, appconnect_s,
                  (unsigned long long)source.used);
    curl_slist_free_all(headers);
    headers = NULL;
    curl_easy_cleanup(curl);
    curl = NULL;
    sceIoClose(source.fd);
    source.fd = -1;
    downloaded = result == CURLE_OK && status >= 200 && status < 300 && source.used > 0;
    if (!downloaded) {
        if (source.exceeded)
            vp_vita_set_error("Imagen original supera 8 MiB");
        else
            set_last_error(result, status, NULL, false);
        goto finish;
    }

finish:
    if (headers != NULL) curl_slist_free_all(headers);
    if (curl != NULL) curl_easy_cleanup(curl);
    if (source.fd >= 0) sceIoClose(source.fd);
    if (!downloaded) (void)sceIoRemove(destination);
    return downloaded;
}

static bool transform_image(const char *source_url, const char *bearer_token,
                            const char *service_url, const char *destination, bool background,
                            const VpRommConfig *config) {
    SceIoStat source_stat;
    char authorization[VP_TEXT+32], session_token[VP_IMAGE_SESSION_TOKEN_MAX];
    char endpoint[VP_URL+64];
    const char *separator;
    bool downloaded=false, official_auth=false;
    int attempt;
    if (!service_url || !destination ||
        !stage_image(source_url,bearer_token,VP_COVER_SOURCE_PATH,config)) return false;

    separator = strchr(service_url, '?') != NULL ? "&" : "?";
    if (snprintf(endpoint, sizeof(endpoint), "%s%swidth=%u&height=%u&mode=%s", service_url, separator,
                  background?480U:256U,background?272U:320U,background?"cover":"contain") >=
             (int)sizeof(endpoint) ||
         !vp_url_escape(endpoint, transform_url, sizeof(transform_url)) ||
         sceIoGetstat(VP_COVER_SOURCE_PATH, &source_stat) < 0 || source_stat.st_size <= 0 ||
         source_stat.st_size > VP_COVER_SOURCE_LIMIT || !make_parent_dirs(destination)) goto finish;

    authorization[0] = '\0';
    official_auth = vp_image_session_active();
    if (official_auth) {
        /* The RomM bearer token is only for the source download; official requests
         * carry the session token instead and never fall back to anonymous access. */
        if (!vp_image_session_ensure(service_url) ||
            !vp_image_session_token(session_token, sizeof(session_token))) goto finish;
        (void)snprintf(authorization, sizeof(authorization), "Authorization: Bearer %s",
                       session_token);
    } else if (bearer_token != NULL && bearer_token[0] != '\0') {
        (void)snprintf(authorization, sizeof(authorization), "Authorization: Bearer %s", bearer_token);
    }

    for (attempt = 0; attempt < 2; attempt++) {
        TransformUploadResult upload_result;
        downloaded = post_transform(transform_url, &source_stat, authorization,
                                    destination, official_auth, config, &upload_result,
                                    VP_COVER_SOURCE_PATH,"application/octet-stream",VP_IMAGE_BATCH_OUTPUT_MAX);
        if (downloaded || !official_auth || attempt != 0) break;
        if (upload_result.status == 401) {
            vp_image_session_invalidate();
            if (!vp_image_session_ensure(service_url) ||
                !vp_image_session_token(session_token, sizeof(session_token))) break;
            (void)snprintf(authorization, sizeof(authorization), "Authorization: Bearer %s",
                           session_token);
        } else if (upload_result.status == 429) {
            (void)vp_image_session_wait_retry_after(upload_result.retry_after);
        } else break;
    }

finish:
    (void)sceIoRemove(VP_COVER_SOURCE_PATH);
    if (!downloaded) (void)sceIoRemove(destination);
    return downloaded;
}

static bool batch_stage(const VpImageTransform *image, const char *path, void *context) {
    VpVitaImageBatch *batch=context;
    return stage_image(image->source_url,image->bearer_token,path,batch->config);
}

static bool batch_post_file(const char *url, const char *token, const char *type,
                            const char *upload, const char *output,
                            VpBatchHttpResult *result, void *context) {
    VpVitaImageBatch *batch=context;
    char authorization[VP_TEXT+VP_IMAGE_SESSION_TOKEN_MAX+32], session[VP_IMAGE_SESSION_TOKEN_MAX];
    SceIoStat stat;
    bool official=batch->official_upload, refreshed=false, waited=false;
    if (!valid_bearer_token(token) || sceIoGetstat(upload,&stat)<0 || stat.st_size<=0 ||
        stat.st_size>(SceOff)(6U*VP_IMAGE_BATCH_SOURCE_MAX+65536U) ||
        !vp_url_escape(url,transform_url,sizeof(transform_url))) return false;
    if (!batch->upload_phase_started) {
        batch->upload_phase_started=true;
        uint64_t started=sceKernelGetSystemTimeWide();
        reset_transform_connection_cache(true);
        log_image_phase(batch->config,"source-to-upload",started,true);
    }
    for (unsigned attempt=0;attempt<3;attempt++) {
        authorization[0]=0;
        if (official) {
            uint64_t started=sceKernelGetSystemTimeWide();
            bool authenticated=vp_image_session_ensure(url) && vp_image_session_token(session,sizeof(session));
            log_image_phase(batch->config,"session",started,authenticated);
            if (!authenticated) return false;
            (void)snprintf(authorization,sizeof(authorization),"Authorization: Bearer %s",session);
        } else if (token && *token)
            (void)snprintf(authorization,sizeof(authorization),"Authorization: Bearer %s",token);
        bool ok=post_transform(transform_url,&stat,authorization,output,true,batch->config,result,
                               upload,type,!strncmp(type,"multipart/",10)?VP_IMAGE_BATCH_RESPONSE_MAX:VP_IMAGE_BATCH_OUTPUT_MAX);
        if (ok) return true;
        if (!official) return result->status>0;
        if (result->status==401 && !refreshed) { vp_image_session_invalidate(); refreshed=true; }
        else if (result->status==429 && !waited) {
            uint64_t started=sceKernelGetSystemTimeWide();
            bool ok=vp_image_session_wait_retry_after(result->retry_after); waited=true;
            log_image_phase(batch->config,"backoff",started,ok);
        } else return result->status>0;
    }
    return false;
}

static void batch_retry(unsigned status, const char *retry_after, void *context) {
    VpVitaImageBatch *batch=context;
    if (!batch->official_upload) return;
    if (status==401) vp_image_session_invalidate();
    else if (status==429) {
        uint64_t started=sceKernelGetSystemTimeWide();
        bool ok=vp_image_session_wait_retry_after(retry_after);
        log_image_phase(batch->config,"backoff",started,ok);
    }
}

static bool batch_cancelled(void *context) {
    VpVitaImageBatch *batch=context;
    return batch->cancelled && batch->cancelled(batch->cancel_context);
}

static uint64_t batch_clock_us(void *context) {
    (void)context;
    return sceKernelGetSystemTimeWide();
}

void vp_vita_transform_images(VpImageTransform *images, size_t count,
                               const char *service_url, void *context) {
    VpVitaImageBatch *batch=context;
    if (!batch || !batch->config || !images || !count || count>VP_IMAGE_BATCH_MAX || !service_url) return;
    batch->official_upload=vp_image_session_active();
    VpImageBatchIO io={.stage=batch_stage,.post=batch_post_file,.retry=batch_retry,
                      .context=batch,.cancelled=batch_cancelled,
                      .single_only=true,
                      .clock_us=batch->config->http_debug?batch_clock_us:NULL};
    uint64_t started=batch_clock_us(batch);
    batch->upload_phase_started=false;
    vp_image_batch_run(images,count,service_url,&batch->transport,&io);
    if (batch->upload_phase_started) {
        uint64_t reset_started=batch_clock_us(batch);
        reset_transform_connection_cache(false);
        log_image_phase(batch->config,"upload-to-source",reset_started,true);
    }
    if (batch->config->http_debug) {
        const VpImageBatchMetrics *m=&batch->transport.metrics;
        FILE *log=fopen("ux0:data/vitashelflauncher/network.log","a");
        if (log) {
            (void)fprintf(log,"event=http-perf stage=batch images=%u staged=%u post_calls=%u attempted_parts=%u ready=%u "
                          "official=%d single=1 total_ms=%.3f stage_ms=%.3f prepare_ms=%.3f publish_ms=%.3f\n",
                          (unsigned)count,(unsigned)m->staged,(unsigned)m->posts,(unsigned)m->parts,
                          (unsigned)m->ready,batch->official_upload?1:0,
                          (double)(batch_clock_us(batch)-started)/1000.0,
                          (double)m->stage_us/1000.0,(double)m->prepare_us/1000.0,
                          (double)m->publish_us/1000.0);
            fclose(log);
        }
    }
}


bool vp_vita_transform_cover(const char *source_url,const char *bearer_token,
                             const char *service_url,const char *destination,void *context) {
    return transform_image(source_url,bearer_token,service_url,destination,false,
                           (const VpRommConfig *)context);
}

bool vp_vita_transform_background(const char *source_url,const char *bearer_token,
                                  const char *service_url,const char *destination,void *context) {
    return transform_image(source_url,bearer_token,service_url,destination,true,
                           (const VpRommConfig *)context);
}

bool vp_vita_launch_uri(const char *uri) {
    if (uri == NULL || uri[0] == '\0') return false;
    return sceAppMgrLaunchAppByUri(0x20000, uri) >= 0;
}
