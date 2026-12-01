#define _POSIX_C_SOURCE 200809L
#include "savestate_http.h"

#include <curl/curl.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define STATE_LIMIT (64U * 1024U * 1024U)
#define PREVIEW_LIMIT (4U * 1024U * 1024U)

typedef struct {
    CURL *curl;
    struct curl_slist *headers;
} Request;

typedef struct {
    char *data;
    size_t capacity;
    size_t used;
    bool exceeded;
} Response;

typedef struct {
    FILE *stream;
    size_t used;
    size_t limit;
    bool exceeded;
    bool failed;
} Download;

typedef struct {
    FILE *stream;
    size_t length;
    size_t remaining;
    bool failed;
} Upload;

typedef struct {
    CURLU *handle;
    char *scheme;
    char *host;
    char *port;
    char *path;
} ParsedUrl;

static void message(char *error, size_t capacity, const char *text) {
    if (error != NULL && capacity != 0) (void)snprintf(error, capacity, "%s", text);
}

static void clear_response(char *response, size_t capacity) {
    if (response != NULL && capacity != 0) response[0] = '\0';
}

static bool ascii_equal(const char *a, const char *b) {
    while (*a != '\0' && *b != '\0') {
        unsigned char x = (unsigned char)*a++;
        unsigned char y = (unsigned char)*b++;
        if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y) return false;
    }
    return *a == *b;
}

static int hex_digit(unsigned char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

/* Reject ambiguous path representations before libcurl can normalize them.
 * In particular, encoded separators/dots and double encoding must not escape a
 * configured reverse-proxy prefix after server-side path normalization. */
static bool safe_path(const char *path) {
    const char *segment = path;
    const char *p;
    for (p = path; ; p++) {
        if (*p == ';' || (*p == '/' && p[1] == '/')) return false;
        if (*p == '%') {
            int high, low, byte;
            if (p[1] == '\0' || p[2] == '\0') return false;
            high = hex_digit((unsigned char)p[1]);
            low = hex_digit((unsigned char)p[2]);
            if (high < 0 || low < 0) return false;
            byte = high * 16 + low;
            if (byte < 32 || byte == 127 || strchr("./\\%;?#", byte) != NULL) return false;
            p += 2;
        } else if (*p == '/' || *p == '\0') {
            size_t length = (size_t)(p - segment);
            if ((length == 1 && segment[0] == '.') ||
                (length == 2 && segment[0] == '.' && segment[1] == '.')) return false;
            if (*p == '\0') break;
            segment = p + 1;
        }
    }
    return true;
}

static void release_url(ParsedUrl *url) {
    curl_free(url->scheme);
    curl_free(url->host);
    curl_free(url->port);
    curl_free(url->path);
    curl_url_cleanup(url->handle);
}

static bool parse_url(const char *text, ParsedUrl *url, bool base) {
    const unsigned char *p;
    char *part = NULL;
    if (text == NULL || strstr(text, "://") == NULL) return false;
    for (p = (const unsigned char *)text; *p != '\0'; p++) {
        if (*p <= 32 || *p == 127 || *p == '\\' || *p == '#') return false;
    }
    url->handle = curl_url();
    if (url->handle == NULL ||
        curl_url_set(url->handle, CURLUPART_URL, text, CURLU_PATH_AS_IS) != CURLUE_OK)
        return false;
    if (curl_url_get(url->handle, CURLUPART_USER, &part, 0) == CURLUE_OK) {
        curl_free(part);
        return false;
    }
    if (base && curl_url_get(url->handle, CURLUPART_QUERY, &part, 0) == CURLUE_OK) {
        curl_free(part);
        return false;
    }
    if (curl_url_get(url->handle, CURLUPART_SCHEME, &url->scheme, 0) != CURLUE_OK ||
        curl_url_get(url->handle, CURLUPART_HOST, &url->host, 0) != CURLUE_OK ||
        curl_url_get(url->handle, CURLUPART_PORT, &url->port, CURLU_DEFAULT_PORT) != CURLUE_OK ||
        curl_url_get(url->handle, CURLUPART_PATH, &url->path, 0) != CURLUE_OK) return false;
    return (ascii_equal(url->scheme, "http") || ascii_equal(url->scheme, "https")) &&
           safe_path(url->path);
}

static bool trusted_url(const VpRommConfig *config, const char *text) {
    ParsedUrl base = {0}, target = {0};
    size_t length;
    bool valid = false;
    const unsigned char *p;
    if (config == NULL || memchr(config->base_url, '\0', sizeof(config->base_url)) == NULL ||
        memchr(config->token, '\0', sizeof(config->token)) == NULL) return false;
    for (p = (const unsigned char *)config->token; *p != '\0'; p++) {
        if (*p < 32 || *p == 127) return false;
    }
    if (!parse_url(config->base_url, &base, true) || !parse_url(text, &target, false)) goto done;
    if (!ascii_equal(base.scheme, target.scheme) || !ascii_equal(base.host, target.host) ||
        strcmp(base.port, target.port) != 0) goto done;
    length = strlen(base.path);
    while (length > 0 && base.path[length - 1] == '/') length--;
    valid = strncmp(base.path, target.path, length) == 0 &&
            (target.path[length] == '\0' || target.path[length] == '/');
done:
    release_url(&base);
    release_url(&target);
    return valid;
}

static void release_request(Request *request) {
    curl_easy_cleanup(request->curl);
    curl_slist_free_all(request->headers);
}

static bool add_header(Request *request, const char *header) {
    struct curl_slist *next = curl_slist_append(request->headers, header);
    if (next == NULL) return false;
    request->headers = next;
    return true;
}

static bool prepare_request(Request *request, const VpRommConfig *config,
                            const char *url, bool binary,
                            char *error, size_t error_capacity) {
    char authorization[sizeof(config->token) + 24];
    message(error, error_capacity, "");
    if (!trusted_url(config, url)) {
        message(error, error_capacity, "Invalid savestate request");
        return false;
    }
    request->curl = curl_easy_init();
    if (request->curl == NULL) goto fail;
    if (!add_header(request, "Accept: application/json") ||
        !add_header(request, "Expect:")) goto fail;
    if (config->token[0] != '\0') {
        (void)snprintf(authorization, sizeof(authorization), "Authorization: Bearer %s", config->token);
        if (!add_header(request, authorization)) goto fail;
    }
#define SET_OPTION(option, value) \
    do { if (curl_easy_setopt(request->curl, option, value) != CURLE_OK) goto fail; } while (0)
    SET_OPTION(CURLOPT_URL, url);
    SET_OPTION(CURLOPT_HTTPHEADER, request->headers);
    SET_OPTION(CURLOPT_NOSIGNAL, 1L);
    SET_OPTION(CURLOPT_CONNECTTIMEOUT, 8L);
    SET_OPTION(CURLOPT_TIMEOUT, binary ? 600L : 30L);
    SET_OPTION(CURLOPT_LOW_SPEED_LIMIT, 128L);
    SET_OPTION(CURLOPT_LOW_SPEED_TIME, 30L);
    SET_OPTION(CURLOPT_FOLLOWLOCATION, 0L);
    SET_OPTION(CURLOPT_MAXREDIRS, 0L);
    SET_OPTION(CURLOPT_SSL_VERIFYPEER, 1L);
    SET_OPTION(CURLOPT_SSL_VERIFYHOST, 2L);
    SET_OPTION(CURLOPT_NETRC, (long)CURL_NETRC_IGNORED);
    SET_OPTION(CURLOPT_PROXY, "");
    SET_OPTION(CURLOPT_VERBOSE, 0L);
#if LIBCURL_VERSION_NUM >= 0x075500
    SET_OPTION(CURLOPT_PROTOCOLS_STR, "http,https");
    SET_OPTION(CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
    SET_OPTION(CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    SET_OPTION(CURLOPT_REDIR_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
    if (config->tls12) {
        SET_OPTION(CURLOPT_SSLVERSION,
                   (long)(CURL_SSLVERSION_TLSv1_2 | CURL_SSLVERSION_MAX_TLSv1_2));
    }
#undef SET_OPTION
    return true;
fail:
    message(error, error_capacity, "Could not prepare savestate request");
    return false;
}

static size_t response_write(char *data, size_t size, size_t count, void *context) {
    Response *response = context;
    size_t bytes;
    if (size != 0 && count > SIZE_MAX / size) {
        response->exceeded = true;
        return 0;
    }
    bytes = size * count;
    if (bytes > response->capacity - 1 - response->used) {
        response->exceeded = true;
        return 0;
    }
    memcpy(response->data + response->used, data, bytes);
    response->used += bytes;
    response->data[response->used] = '\0';
    return bytes;
}

static long perform_json(Request *request, Response *response,
                          char *error, size_t error_capacity) {
    CURLcode result;
    long status = 0;
    if (curl_easy_setopt(request->curl, CURLOPT_WRITEFUNCTION, response_write) != CURLE_OK ||
        curl_easy_setopt(request->curl, CURLOPT_WRITEDATA, response) != CURLE_OK) {
        message(error, error_capacity, "Could not prepare savestate request");
        return 0;
    }
    result = curl_easy_perform(request->curl);
    if (response->exceeded) {
        message(error, error_capacity, "Savestate response is too large");
    } else if (result != CURLE_OK ||
               curl_easy_getinfo(request->curl, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK ||
               status == 0) {
        message(error, error_capacity, "Savestate transfer failed");
    } else {
        if (status < 200 || status >= 300)
            message(error, error_capacity, "Savestate server rejected request");
        return status;
    }
    return 0;
}

long vp_states_http_json(const VpRommConfig *config, const char *url,
                         char *response, size_t capacity,
                         char *error, size_t error_capacity) {
    Request request = {0};
    Response buffer = {response, capacity, 0, false};
    long status = 0;
    clear_response(response, capacity);
    if (response == NULL || capacity == 0) {
        message(error, error_capacity, "Invalid savestate request");
        return 0;
    }
    if (prepare_request(&request, config, url, false, error, error_capacity))
        status = perform_json(&request, &buffer, error, error_capacity);
    release_request(&request);
    if (status == 0) clear_response(response, capacity);
    return status;
}

static size_t download_write(char *data, size_t size, size_t count, void *context) {
    Download *file = context;
    size_t bytes;
    if (size != 0 && count > SIZE_MAX / size) {
        file->exceeded = true;
        return 0;
    }
    bytes = size * count;
    if (bytes > file->limit - file->used) {
        file->exceeded = true;
        return 0;
    }
    if (fwrite(data, 1, bytes, file->stream) != bytes || ferror(file->stream)) {
        file->failed = true;
        return 0;
    }
    file->used += bytes;
    return bytes;
}

bool vp_states_http_download(const VpRommConfig *config, const char *url,
                             const char *staging, size_t max_bytes,
                             char *error, size_t error_capacity) {
    Request request = {0};
    Download file = {NULL, 0, max_bytes, false, false};
    CURLcode result;
    long status = 0;
    int fd;
    bool created = false, success = false;
    if (staging == NULL || staging[0] == '\0' || max_bytes == 0) {
        message(error, error_capacity, "Invalid savestate request");
        return false;
    }
    if (!prepare_request(&request, config, url, true, error, error_capacity)) goto done;
    fd = open(staging, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) {
        message(error, error_capacity, "Could not create savestate staging file");
        goto done;
    }
    created = true;
    file.stream = fdopen(fd, "wb");
    if (file.stream == NULL) {
        (void)close(fd);
        message(error, error_capacity, "Could not create savestate staging file");
        goto done;
    }
    if (curl_easy_setopt(request.curl, CURLOPT_WRITEFUNCTION, download_write) != CURLE_OK ||
        curl_easy_setopt(request.curl, CURLOPT_WRITEDATA, &file) != CURLE_OK) {
        message(error, error_capacity, "Could not prepare savestate request");
        goto done;
    }
    result = curl_easy_perform(request.curl);
    if (fflush(file.stream) != 0 || ferror(file.stream)) file.failed = true;
    if (fclose(file.stream) != 0) file.failed = true;
    file.stream = NULL;
    if (file.failed) {
        message(error, error_capacity, "Could not write savestate staging file");
    } else if (file.exceeded) {
        message(error, error_capacity, "Savestate download is too large");
    } else if (result != CURLE_OK ||
               curl_easy_getinfo(request.curl, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK) {
        message(error, error_capacity, "Savestate transfer failed");
    } else if (status < 200 || status >= 300) {
        message(error, error_capacity, "Savestate server rejected request");
    } else if (file.used == 0) {
        message(error, error_capacity, "Savestate download is empty");
    } else {
        success = true;
    }
done:
    if (file.stream != NULL) (void)fclose(file.stream);
    release_request(&request);
    if (created && !success) (void)remove(staging);
    return success;
}

static bool valid_filename(const char *name) {
    const unsigned char *p;
    if (name == NULL || name[0] == '\0' || strlen(name) > 255 ||
        strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return false;
    for (p = (const unsigned char *)name; *p != '\0'; p++) {
        if (*p < 32 || *p == 127 || strchr("/\\\"'", *p) != NULL) return false;
    }
    return true;
}

static bool open_upload(Upload *file, const char *path, size_t limit) {
    struct stat info;
    int fd;
    if (path == NULL || path[0] == '\0') return false;
    /* Nonblocking open prevents a replaced source path/FIFO from wedging the
     * worker before fstat can reject it. Only the opened regular file is used. */
    fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) return false;
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size <= 0 ||
        (uintmax_t)info.st_size > limit) {
        (void)close(fd);
        return false;
    }
    file->stream = fdopen(fd, "rb");
    if (file->stream == NULL) {
        (void)close(fd);
        return false;
    }
    file->length = (size_t)info.st_size;
    file->remaining = file->length;
    return true;
}

static bool preview_png(Upload *file) {
    static const unsigned char start[] = {137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13,
                                          'I', 'H', 'D', 'R'};
    static const unsigned char end[] = {0, 0, 0, 0, 'I', 'E', 'N', 'D', 174, 66, 96, 130};
    unsigned char header[33], tail[12];
    if (file->length < sizeof(header) + sizeof(tail) ||
        fread(header, 1, sizeof(header), file->stream) != sizeof(header) ||
        memcmp(header, start, sizeof(start)) != 0 ||
        fseek(file->stream, -(long)sizeof(tail), SEEK_END) != 0 ||
        fread(tail, 1, sizeof(tail), file->stream) != sizeof(tail) ||
        memcmp(tail, end, sizeof(end)) != 0 || ferror(file->stream) ||
        fseek(file->stream, 0, SEEK_SET) != 0) return false;
    return true;
}

static size_t upload_read(char *data, size_t size, size_t count, void *context) {
    Upload *file = context;
    size_t wanted, got;
    if (size != 0 && count > SIZE_MAX / size) goto fail;
    wanted = size * count;
    if (wanted > file->remaining) wanted = file->remaining;
    if (wanted == 0) return 0;
    got = fread(data, 1, wanted, file->stream);
    if (got != wanted || ferror(file->stream)) goto fail;
    file->remaining -= got;
    return got;
fail:
    file->failed = true;
    return CURL_READFUNC_ABORT;
}

static bool add_file(curl_mime *mime, Upload *file, const char *field,
                      const char *filename, const char *type) {
    curl_mimepart *part = curl_mime_addpart(mime);
    return part != NULL && curl_mime_name(part, field) == CURLE_OK &&
           curl_mime_filename(part, filename) == CURLE_OK &&
           curl_mime_type(part, type) == CURLE_OK &&
           curl_mime_data_cb(part, (curl_off_t)file->length, upload_read,
                             NULL, NULL, file) == CURLE_OK;
}

static void json_space(const char **text) {
    while (**text != '\0' && strchr(" \t\r\n", **text) != NULL) (*text)++;
}

static bool json_string(const char **text) {
    const char *p = *text;
    if (*p++ != '"') return false;
    while (*p != '\0' && *p != '"') {
        if ((unsigned char)*p < 32) return false;
        if (*p++ == '\\') {
            unsigned int i;
            if (*p == '\0') return false;
            if (*p == 'u') {
                p++;
                for (i = 0; i < 4; i++) {
                    if (hex_digit((unsigned char)*p) < 0) return false;
                    p++;
                }
            } else if (strchr("\"\\/bfnrt", *p++) == NULL) return false;
        }
    }
    if (*p != '"') return false;
    *text = p + 1;
    return true;
}

static bool json_value(const char **text, unsigned int depth) {
    const char *p;
    char close;
    if (depth > 16) return false;
    json_space(text);
    p = *text;
    if (*p == '"') return json_string(text);
    if (*p == '{' || *p == '[') {
        bool object = *p == '{';
        close = object ? '}' : ']';
        (*text)++;
        json_space(text);
        if (**text == close) { (*text)++; return true; }
        for (;;) {
            if (object) {
                if (!json_string(text)) return false;
                json_space(text);
                if (**text != ':') return false;
                (*text)++;
            }
            if (!json_value(text, depth + 1)) return false;
            json_space(text);
            if (**text == close) { (*text)++; return true; }
            if (**text != ',') return false;
            (*text)++;
            json_space(text);
        }
    }
    if (strncmp(p, "true", 4) == 0) p += 4;
    else if (strncmp(p, "false", 5) == 0) p += 5;
    else if (strncmp(p, "null", 4) == 0) p += 4;
    else {
        if (*p == '-') p++;
        if (*p == '0') p++;
        else {
            if (*p < '1' || *p > '9') return false;
            do { p++; } while (*p >= '0' && *p <= '9');
        }
        if (*p == '.') {
            p++;
            if (*p < '0' || *p > '9') return false;
            do { p++; } while (*p >= '0' && *p <= '9');
        }
        if (*p == 'e' || *p == 'E') {
            p++;
            if (*p == '+' || *p == '-') p++;
            if (*p < '0' || *p > '9') return false;
            do { p++; } while (*p >= '0' && *p <= '9');
        }
    }
    *text = p;
    return true;
}

static bool valid_json(const Response *response) {
    const char *p = response->data;
    if (response->used == 0 || memchr(p, '\0', response->used) != NULL ||
        !json_value(&p, 0)) return false;
    json_space(&p);
    return *p == '\0';
}

static bool upload(bool save, bool put, const VpRommConfig *config, const char *url,
                           const char *source, const char *remote_filename,
                           const char *preview, char *response, size_t capacity,
                           char *error, size_t error_capacity) {
    Request request = {0};
    Response buffer = {response, capacity, 0, false};
    Upload state = {0}, screenshot = {0};
    curl_mime *mime = NULL;
    char screenshot_name[260];
    long status = 0;
    bool success = false;
    clear_response(response, capacity);
    if (response == NULL || capacity == 0 || !valid_filename(remote_filename)) {
        message(error, error_capacity, "Invalid savestate request");
        return false;
    }
    if (!prepare_request(&request, config, url, true, error, error_capacity)) goto done;
    if (!open_upload(&state, source, STATE_LIMIT)) {
        message(error, error_capacity, "Invalid savestate upload file");
        goto done;
    }
    if (preview != NULL && preview[0] != '\0' &&
        (!open_upload(&screenshot, preview, PREVIEW_LIMIT) || !preview_png(&screenshot))) {
        message(error, error_capacity, "Invalid savestate preview");
        goto done;
    }
    /* RomM associates the thumbnail by filename stem, not by multipart order. */
    {
        const char *dot = strrchr(remote_filename, '.');
        size_t stem = dot ? (size_t)(dot - remote_filename) : strlen(remote_filename);
        (void)snprintf(screenshot_name, sizeof(screenshot_name), "%.*s.png", (int)stem, remote_filename);
    }
    mime = curl_mime_init(request.curl);
    if (mime == NULL || !add_file(mime, &state, save ? "saveFile" : "stateFile", remote_filename,
                                   "application/octet-stream") ||
        (screenshot.stream != NULL && !add_file(mime, &screenshot, "screenshotFile",
                                                screenshot_name, "image/png")) ||
        curl_easy_setopt(request.curl, CURLOPT_MIMEPOST, mime) != CURLE_OK ||
        (put && curl_easy_setopt(request.curl, CURLOPT_CUSTOMREQUEST, "PUT") != CURLE_OK)) {
        message(error, error_capacity, "Could not prepare savestate request");
        goto done;
    }
    status = perform_json(&request, &buffer, error, error_capacity);
    if (state.failed || screenshot.failed) {
        message(error, error_capacity, "Could not read savestate upload file");
    } else if (status >= 200 && status < 300) {
        if (state.remaining != 0 || screenshot.remaining != 0) {
            message(error, error_capacity, "Could not read savestate upload file");
        } else if (!valid_json(&buffer)) {
            message(error, error_capacity, "Invalid savestate upload response");
        } else {
            success = true;
        }
    }
done:
    curl_mime_free(mime);
    release_request(&request);
    if (state.stream != NULL && fclose(state.stream) != 0) {
        success = false;
        message(error, error_capacity, "Could not read savestate upload file");
    }
    if (screenshot.stream != NULL && fclose(screenshot.stream) != 0) {
        success = false;
        message(error, error_capacity, "Could not read savestate upload file");
    }
    if (!success) clear_response(response, capacity);
    return success;
}

bool vp_states_http_upload(const VpRommConfig *config, const char *url,
                            const char *source, const char *remote_filename,
                            const char *preview, char *response, size_t capacity,
                            char *error, size_t error_capacity) {
    return upload(false,false,config,url,source,remote_filename,preview,response,capacity,error,error_capacity);
}
bool vp_saves_http_upload(const VpRommConfig *config, const char *url,
                           const char *source, const char *remote_filename,
                           char *response, size_t capacity, char *error, size_t error_capacity) {
    return upload(true,false,config,url,source,remote_filename,NULL,response,capacity,error,error_capacity);
}
bool vp_states_http_update(const VpRommConfig *config, const char *url,
                            const char *source, const char *remote_filename,
                            const char *preview, char *response, size_t capacity,
                            char *error, size_t error_capacity) {
    return upload(false,true,config,url,source,remote_filename,preview,response,capacity,error,error_capacity);
}
bool vp_saves_http_update(const VpRommConfig *config, const char *url,
                           const char *source, const char *remote_filename,
                           char *response, size_t capacity, char *error, size_t error_capacity) {
    return upload(true,true,config,url,source,remote_filename,NULL,response,capacity,error,error_capacity);
}
