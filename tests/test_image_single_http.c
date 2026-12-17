#include "image_batch_transport.h"
#include <assert.h>
#include <curl/curl.h>
#include <string.h>

static CURL *curl;
static bool direct;
static unsigned posts;

static bool stage(const VpImageTransform *image, const char *path, void *context) {
    unsigned char buffer[4096];
    (void)context;
    memset(buffer, image->source_url[0], sizeof(buffer));
    FILE *file = fopen(path, "wb");
    assert(file);
    for (unsigned i = 0; i < 64; i++)
        assert(fwrite(buffer, 1, sizeof(buffer), file) == sizeof(buffer));
    return fclose(file) == 0;
}

static bool post(const char *url, const char *token, const char *type,
                 const char *upload, const char *response,
                 VpBatchHttpResult *result, void *context) {
    (void)token; (void)context;
    FILE *in = fopen(upload, "rb"), *out = fopen(response, "wb");
    assert(in && out && !fseek(in, 0, SEEK_END));
    long length = ftell(in);
    assert(length > 0 && !fseek(in, 0, SEEK_SET));
    char header[160];
    assert(snprintf(header, sizeof(header), "Content-Type: %s", type) < (int)sizeof(header));
    struct curl_slist *headers = curl_slist_append(NULL, header);
    assert(headers);
    headers = curl_slist_append(headers, "Expect: 100-continue");
    assert(headers);
    assert(curl_easy_setopt(curl, CURLOPT_URL, url) == CURLE_OK);
    assert(curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers) == CURLE_OK);
    assert(curl_easy_setopt(curl, CURLOPT_POST, 1L) == CURLE_OK);
    assert(curl_easy_setopt(curl, CURLOPT_READDATA, in) == CURLE_OK);
    assert(curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)length) == CURLE_OK);
    assert(curl_easy_setopt(curl, CURLOPT_WRITEDATA, out) == CURLE_OK);
    /* Scale the real-Vita deadline/rate scenario down to a bounded host test. */
    assert(curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 5000L) == CURLE_OK);
    assert(curl_easy_setopt(curl, CURLOPT_MAX_SEND_SPEED_LARGE, (curl_off_t)65536) == CURLE_OK);
    CURLcode code = curl_easy_perform(curl);
    assert(curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result->status) == CURLE_OK);
    posts++;
    if (direct) {
        long connections = -1;
        assert(!strcmp(type, "application/octet-stream") && length == 262144);
        assert(code == CURLE_OK && result->status == 200);
        assert(curl_easy_getinfo(curl, CURLINFO_NUM_CONNECTS, &connections) == CURLE_OK);
        assert(connections == (posts == 1 ? 1 : 0));
    } else {
        curl_off_t sent = 0;
        assert(code == CURLE_OPERATION_TIMEDOUT && result->status == 100);
        assert(curl_easy_getinfo(curl, CURLINFO_SIZE_UPLOAD_T, &sent) == CURLE_OK);
        assert(sent > 0 && sent < length);
    }
    curl_slist_free_all(headers);
    assert(!fclose(in) && !fclose(out));
    return code == CURLE_OK;
}

int main(int argc, char **argv) {
    assert(argc == 3 && curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
    direct = !strcmp(argv[2], "single");
    curl = curl_easy_init(); assert(curl);
    VpImageTransform images[2] = {{"A", NULL, "a.png", false, false},
                                {"B", NULL, "b.png", true, false}};
    VpImageBatchTransport state = {0};
    VpImageBatchIO io = {.stage=stage, .post=post, .single_only=direct};
    vp_image_batch_run(images, 2, argv[1], &state, &io);
    assert(posts == (direct ? 2U : 1U));
    for (unsigned i = 0; i < 2; i++) {
        assert(images[i].ready == direct);
        if (direct) {
            FILE *file = fopen(images[i].destination, "rb");
            assert(file && !fseek(file, 29, SEEK_SET) && fgetc(file) == 'A' + (int)i);
            fclose(file);
        }
    }
    assert(!fopen("a.png.batch", "rb") && !fopen("a.png.response", "rb"));
    assert(!fopen("a.png.source", "rb") && !fopen("b.png.source", "rb"));
    curl_easy_cleanup(curl); curl_global_cleanup();
    return 0;
}
