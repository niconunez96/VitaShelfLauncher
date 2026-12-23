#include "updater.h"
#include "update_install.h"
#include <curl/curl.h>
#include <dirent.h>
#include <openssl/evp.h>
#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define RELEASES "https://github.com/niconunez96/VitaShelfLauncher/releases/"
static char current[32], manifest[17000];
static VpRelease release;
static atomic_int result, percent;
static atomic_bool running;
static VpReleaseStatus check_status;

typedef struct {
    FILE *file;
    size_t used, limit;
} Transfer;

static size_t receive(char *data, size_t size, size_t count, void *opaque) {
    Transfer *t = opaque;
    size_t n = size * count;
    if (n > t->limit - t->used) return 0;
    if (t->file) {
        if (fwrite(data, 1, n, t->file) != n) return 0;
        percent = (int)((t->used + n) * 100ULL / t->limit);
    } else {
        if (memchr(data, 0, n)) return 0;
        memcpy(manifest + t->used, data, n);
    }
    t->used += n;
    return n;
}

static bool fetch(const char *url, Transfer *t) {
    CURL *c = curl_easy_init();
    long status = 0;
    if (!c) return false;
    bool ok = curl_easy_setopt(c, CURLOPT_URL, url) == CURLE_OK &&
        curl_easy_setopt(c, CURLOPT_CAINFO, "app0:update-ca.pem") == CURLE_OK &&
        curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "https") == CURLE_OK &&
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L) == CURLE_OK &&
        curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L) == CURLE_OK &&
        curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L) == CURLE_OK &&
        curl_easy_setopt(c, CURLOPT_TIMEOUT, t->file ? 300L : 20L) == CURLE_OK &&
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, receive) == CURLE_OK &&
        curl_easy_setopt(c, CURLOPT_WRITEDATA, t) == CURLE_OK &&
        curl_easy_perform(c) == CURLE_OK &&
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status) == CURLE_OK && status == 200;
    curl_easy_cleanup(c);
    return ok;
}

static bool verified(void) {
    unsigned char block[8192], digest[EVP_MAX_MD_SIZE];
    char hex[65];
    FILE *file = fopen(UPDATE_VPK, "rb");
    if (!file) return false;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    bool ok = ctx && EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) == 1;
    size_t n;
    while (ok && (n = fread(block, 1, sizeof(block), file)))
        ok = EVP_DigestUpdate(ctx, block, n) == 1;
    ok = ok && !ferror(file) && EVP_DigestFinal_ex(ctx, digest, NULL) == 1;
    EVP_MD_CTX_free(ctx);
    fclose(file);
    if (!ok) return false;
    for (int i = 0; i < 32; i++) snprintf(hex + 2*i, 3, "%02x", digest[i]);
    return !strcmp(hex, release.digest);
}

static void clear_stage(const char *path, int depth) {
    if (depth > 10) return;
    DIR *dir = opendir(path);
    if (!dir) return;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        char child[512];
        const char *name = entry->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..") || strpbrk(name, ":/\\")) continue;
        if (snprintf(child, sizeof(child), "%s/%s", path, name) >= (int)sizeof(child)) continue;
        if (unlink(child)) clear_stage(child, depth + 1);
    }
    closedir(dir);
    rmdir(path);
}

static VpUpdateState download(void) {
    char url[256];
    uint64_t total, available;
    clear_stage(UPDATE_ROOT, 0);
    remove(UPDATE_VPK);
    if (sceAppMgrGetDevInfo("ux0:", &total, &available) < 0) return VP_UPDATE_ERROR;
    if (available < release.size + release.expanded + 8ULL*1024*1024) return VP_UPDATE_SPACE;
    snprintf(url, sizeof(url), RELEASES "download/%s/VitaShelfLauncher-%s.vpk", release.tag, release.tag);
    Transfer t = {fopen(UPDATE_VPK, "wb"), 0, release.size};
    if (!t.file) return VP_UPDATE_ERROR;
    bool ok = fetch(url, &t);
    ok = fclose(t.file) == 0 && ok && t.used == release.size && verified() && vp_stage_update();
    remove(UPDATE_VPK);
    if (!ok) clear_stage(UPDATE_ROOT, 0);
    return ok ? VP_UPDATE_READY : VP_UPDATE_ERROR;
}

static void *worker(void *install) {
    if (install) result = download();
    else {
        Transfer t = {NULL, 0, sizeof(manifest)-1};
        if (fetch(RELEASES "latest/download/update.txt", &t)) {
            manifest[t.used] = '\0';
            check_status = vp_update_parse(&release, current, manifest);
        }
        if (check_status == VP_RELEASE_NEW)
            result = remove(UPDATE_FAILED) == 0 ? VP_UPDATE_ERROR : VP_UPDATE_OFFER;
    }
    running = false;
    return NULL;
}

static void start(bool install) {
    pthread_t thread;
    if (!install) check_status = VP_RELEASE_INVALID;
    running = true;
    percent = 0;
    if (pthread_create(&thread, NULL, worker, install ? &release : NULL) == 0) pthread_detach(thread);
    else {
        if (install) result = VP_UPDATE_ERROR;
        running = false;
    }
}

const char *vp_update_init(void) {
#ifdef VP_UPDATE_PREVIEW
    static const char sample[] =
        "v0.24.0\n6291456\n10485760\n"
        "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n"
        "Preview only: Accept and Skip close this dialog.\n"
        "No files will be downloaded or installed.\n"
        "What's new in this sample release:\n"
        "* Check for new versions at launch\n"
        "* Read release notes on your Vita\n"
        "* Scroll with Up and Down or tap the arrows\n"
        "* Check available storage before downloading\n"
        "* Verify downloads before installation\n"
        "* Skip an update until the next launch";
    if (vp_update_parse(&release, "v0.23.0", sample) == VP_RELEASE_NEW) result = VP_UPDATE_OFFER;
    return "v0.23.0";
#else
    FILE *file = fopen("app0:release.txt", "rb");
    if (!file) return VP_APP_VERSION;
    size_t n = fread(current, 1, sizeof(current), file);
    fclose(file);
    if (!n || n == sizeof(current)) {
        current[0] = '\0';
        return VP_APP_VERSION;
    }
    start(false);
    return current;
#endif
}

bool vp_update_idle(void) { return !running; }

void vp_update_check(VpUpdateView *view) {
    if (view->checking || view->state) return;
    view->checking = true;
    if (running || result) return; /* Join a startup check or its pending offer. */
#ifdef VP_UPDATE_PREVIEW
    result = VP_UPDATE_OFFER;
#else
    if (*current) start(false);
#endif
}

bool vp_update_poll(VpUpdateView *view, bool can_open, unsigned pressed, int tap) {
    view->notice = NULL;
    if (view->checking && !running && !result) {
        view->checking = false;
        if (!*current) view->notice = "Actualizaciones disponibles solo en versiones oficiales";
        else if (check_status == VP_RELEASE_CURRENT) view->notice = "VitaShelf está actualizado";
        else view->notice = "No se pudieron buscar actualizaciones. Inténtalo de nuevo";
    }
    if (!view->state && !can_open) return false;
    view->percent = percent;
    if (!running && result) {
        view->release = &release;
        view->state = atomic_exchange(&result, VP_UPDATE_NONE);
        view->checking = false;
        view->row = 0;
        view->choice = 0;
        if (view->state == VP_UPDATE_READY) {
            sceAppMgrLoadExec("app0:updater.self", NULL, NULL);
            view->state = VP_UPDATE_ERROR; /* successful handoff never returns */
        }
        return true; /* never accept the input that opened the dialog */
    }
    if (!view->state) return false;
    if (view->state == VP_UPDATE_BUSY) return true;
    if (pressed & SCE_CTRL_LEFT) view->choice = 0;
    if (pressed & SCE_CTRL_RIGHT) view->choice = 1;
    if ((pressed & SCE_CTRL_UP || tap == 2) && view->row) view->row--;
    if ((pressed & SCE_CTRL_DOWN || tap == 3) && view->row + VP_UPDATE_ROWS < release.count) view->row++;
    if (tap == 0 || tap == 1) {
        view->choice = tap;
        pressed |= SCE_CTRL_CROSS;
    }
    if (pressed & SCE_CTRL_CIRCLE || ((pressed & SCE_CTRL_CROSS) && view->choice))
        view->state = VP_UPDATE_NONE;
    else if (pressed & SCE_CTRL_CROSS) {
#ifdef VP_UPDATE_PREVIEW
        view->state = VP_UPDATE_NONE;
#else
        view->state = VP_UPDATE_BUSY;
        view->percent = 0;
        start(true);
#endif
    }
    return true;
}
