/* Public API driver; link-time stdio faults exercise otherwise rare I/O errors. */
#include "savestate_http.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *fault;
static FILE *failed_stream;
static FILE *preview_stream;
static unsigned int preview_reads;
size_t __real_fread(void *data, size_t size, size_t count, FILE *stream);
size_t __real_fwrite(const void *data, size_t size, size_t count, FILE *stream);
int __real_ferror(FILE *stream);
int __real_fflush(FILE *stream);
int __real_fclose(FILE *stream);

size_t __wrap_fread(void *data, size_t size, size_t count, FILE *stream) {
    if (strcmp(fault, "preview-read") == 0) {
        if (preview_stream == NULL && size * count == 33) preview_stream = stream;
        if (stream == preview_stream && ++preview_reads > 2) {
            failed_stream = stream;
            return 0;
        }
    }
    if (strcmp(fault, "read") == 0 || strcmp(fault, "eof") == 0) {
        failed_stream = stream;
        return 0;
    }
    return __real_fread(data, size, count, stream);
}

size_t __wrap_fwrite(const void *data, size_t size, size_t count, FILE *stream) {
    failed_stream = stream;
    if (strcmp(fault, "write") == 0) return 0;
    return __real_fwrite(data, size, count, stream);
}

int __wrap_ferror(FILE *stream) {
    if (stream == failed_stream && (strcmp(fault, "read") == 0 ||
                                    strcmp(fault, "preview-read") == 0)) return 1;
    return __real_ferror(stream);
}

int __wrap_fflush(FILE *stream) {
    if (stream == failed_stream && strcmp(fault, "flush") == 0) return EOF;
    return __real_fflush(stream);
}

int __wrap_fclose(FILE *stream) {
    int result = __real_fclose(stream);
    if (stream == failed_stream && strcmp(fault, "close") == 0) return EOF;
    return result;
}

int main(int argc, char **argv) {
    VpRommConfig config = {0};
    char response[256] = "stale";
    char error[128] = "stale";
    long result;
    size_t capacity;
    if (argc != 12) return 2;
    (void)snprintf(config.base_url, sizeof(config.base_url), "%s", argv[2]);
    (void)snprintf(config.token, sizeof(config.token), "%s", argv[4]);
    config.tls12 = true;
    config.http_debug = true;
    config.tls_debug = true;
    capacity = (size_t)strtoul(argv[10], NULL, 10);
    if (capacity > sizeof(response)) return 2;
    fault = argv[11];
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return 2;
    if (strcmp(argv[1], "json") == 0) {
        result = vp_states_http_json(&config, argv[3], response, capacity,
                                     error, sizeof(error));
    } else if (strcmp(argv[1], "download") == 0) {
        response[0] = '\0';
        result = vp_states_http_download(&config, argv[3], argv[5],
                                         (size_t)strtoul(argv[9], NULL, 10),
                                         error, sizeof(error));
    } else if (strcmp(argv[1], "update-save") == 0) {
        result = vp_saves_http_update(&config, argv[3], argv[6], argv[7],
                                      response, capacity, error, sizeof(error));
    } else if (strcmp(argv[1], "update") == 0) {
        result = vp_states_http_update(&config, argv[3], argv[6], argv[7],
                                       strcmp(argv[8], "-") == 0 ? NULL : argv[8],
                                       response, capacity, error, sizeof(error));
    } else if (strcmp(argv[1], "upload-save") == 0) {
        result = vp_saves_http_upload(&config, argv[3], argv[6], argv[7],
                                      response, capacity, error, sizeof(error));
    } else {
        result = vp_states_http_upload(&config, argv[3], argv[6], argv[7],
                                       strcmp(argv[8], "-") == 0 ? NULL : argv[8],
                                       response, capacity, error, sizeof(error));
    }
    curl_global_cleanup();
    (void)printf("%ld\n%s\n%s\n", result, capacity != 0 ? response : "", error);
    return 0;
}
