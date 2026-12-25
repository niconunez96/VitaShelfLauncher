#include "updater.h"
#include "update_install.h"
#include "update_log.h"
#include "update_ca.h"
#include "vita_titles.h"
#include <psp2/promoterutil.h>
#include <psp2/sysmodule.h>
#include <curl/curl.h>
#include <dirent.h>
#include <malloc.h>
#include <openssl/evp.h>
#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <sys/stat.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RELEASES "https://github.com/niconunez96/VitaShelfLauncher/releases/"
#define UPDATE_CA_PATH "app0:update-ca.pem"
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
    if (n > t->limit - t->used) {
        update_log("response exceeds limit=%lu used=%lu chunk=%lu", (unsigned long)t->limit,
                   (unsigned long)t->used, (unsigned long)n);
        return 0;
    }
    if (t->file) {
        if (fwrite(data, 1, n, t->file) != n) {
            update_log("VPK write failed errno=%d", errno);
            return 0;
        }
        percent = (int)((t->used + n) * 100ULL / t->limit);
    } else {
        if (memchr(data, 0, n)) {
            update_log("manifest contains NUL");
            return 0;
        }
        memcpy(manifest + t->used, data, n);
    }
    t->used += n;
    return n;
}

static void log_transfer(CURL *c, size_t bytes) {
    long redirects = -1, verify = -1, os = -1;
    double dns = -1, tcp = -1, tls = -1, total = -1;
    char *url = NULL;
    curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &url);
    curl_easy_getinfo(c, CURLINFO_REDIRECT_COUNT, &redirects);
    curl_easy_getinfo(c, CURLINFO_SSL_VERIFYRESULT, &verify);
    curl_easy_getinfo(c, CURLINFO_OS_ERRNO, &os);
    curl_easy_getinfo(c, CURLINFO_NAMELOOKUP_TIME, &dns);
    curl_easy_getinfo(c, CURLINFO_CONNECT_TIME, &tcp);
    curl_easy_getinfo(c, CURLINFO_APPCONNECT_TIME, &tls);
    curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &total);
    /* Release redirects carry signed URLs. Only expose the host. */
    const char *host = url && !strncmp(url, "https://", 8) ? url + 8 : "unknown";
    size_t len = strcspn(host, "/?#");
    if (len > 253 || len > strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-")) {
        host = "redacted";
        len = strlen(host);
    }
    update_log("host=%.*s redirects=%ld bytes=%lu ssl_verify=%ld os_errno=%ld elapsed_ms dns=%ld tcp=%ld tls=%ld total=%ld",
               (int)len, host, redirects, (unsigned long)bytes, verify, os, (long)(dns*1000), (long)(tcp*1000),
               (long)(tls*1000), (long)(total*1000));
}

static void log_heap(const char *stage) {
    struct mallinfo m = mallinfo();
    update_log("ca-minimal %s arena=%lu used=%lu free_in_arena=%lu", stage,
               (unsigned long)m.arena, (unsigned long)m.uordblks,
               (unsigned long)m.fordblks);
}

static X509_STORE *read_ca(void) {
    FILE *file = fopen(UPDATE_CA_PATH, "rb");
    if (!file) {
        update_log(UPDATE_CA_PATH " open failed errno=%d", errno);
        return NULL;
    }
    long length = fseek(file, 0, SEEK_END) ? -1 : ftell(file);
    if (length <= 0 || length > 1024 * 1024 || fseek(file, 0, SEEK_SET)) {
        update_log("CA bundle invalid size or seek failed bytes=%ld errno=%d", length, errno);
        fclose(file);
        return NULL;
    }
    X509_STORE *store = X509_STORE_new();
    CURLcode rc = store ? update_read_ca(file, store) : CURLE_OUT_OF_MEMORY;
    if (rc != CURLE_OK) {
        log_heap("CA-failure-before-cleanup");
        CRYPTO_RWLOCK *probe = CRYPTO_THREAD_lock_new();
        update_log("CA lock probe=%s", probe ? "ok" : "failed");
        if (probe) CRYPTO_THREAD_lock_free(probe);
    }
    fclose(file);
    if (rc != CURLE_OK) {
        X509_STORE_free(store);
        update_log("CA load failed curl=%d", (int)rc);
        return NULL;
    }
    return store;
}

static bool fetch(const char *url, Transfer *t) {
    char error[CURL_ERROR_SIZE] = {0};
    long timeout = t->file ? 300L : 20L;
    update_log("fetch %s connect_timeout=8s timeout=%lds", url, timeout);
    CURL *c = curl_easy_init();
    long status = 0;
    if (!c) {
        update_log("curl_easy_init failed");
        return false;
    }
    log_heap("before-CA");
    X509_STORE *store = read_ca();
    log_heap("after-CA");
    bool ok = false;
    if (!store) goto cleanup;
    CURLcode rc;
#define SET_OPTION(key, value) do { \
    rc = curl_easy_setopt(c, key, value); \
    if (rc != CURLE_OK) { \
        update_log(#key " failed curl=%d %s", (int)rc, curl_easy_strerror(rc)); \
        goto cleanup; \
    } \
} while (0)
    SET_OPTION(CURLOPT_ERRORBUFFER, error);
    SET_OPTION(CURLOPT_URL, url);
    SET_OPTION(CURLOPT_CAINFO, NULL);
    SET_OPTION(CURLOPT_CAPATH, NULL);
    SET_OPTION(CURLOPT_SSL_VERIFYPEER, 1L);
    SET_OPTION(CURLOPT_SSL_VERIFYHOST, 2L);
    SET_OPTION(CURLOPT_SSL_CTX_DATA, store);
    SET_OPTION(CURLOPT_SSL_CTX_FUNCTION, update_import_ca);
    SET_OPTION(CURLOPT_REDIR_PROTOCOLS_STR, "https");
    SET_OPTION(CURLOPT_FOLLOWLOCATION, 1L);
    SET_OPTION(CURLOPT_MAXREDIRS, 5L);
    SET_OPTION(CURLOPT_CONNECTTIMEOUT, 8L);
    SET_OPTION(CURLOPT_TIMEOUT, timeout);
    SET_OPTION(CURLOPT_WRITEFUNCTION, receive);
    SET_OPTION(CURLOPT_WRITEDATA, t);
#undef SET_OPTION
    rc = curl_easy_perform(c);
    log_heap("after-transfer");
    CURLcode info = curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    error[strcspn(error, "?\r\n")] = 0;
    update_log("curl=%d %s detail=%s http=%ld getinfo=%d", (int)rc, curl_easy_strerror(rc),
               strstr(error, "://") ? "[URL redacted]" : error, status, (int)info);
    log_transfer(c, t->used);
    ok = rc == CURLE_OK && info == CURLE_OK && status == 200;
cleanup:
    curl_easy_cleanup(c);
    X509_STORE_free(store);
    log_heap("after-cleanup");
    return ok;
}

static bool file_digest(const char *path, char hex[65]) {
    unsigned char block[8192], digest[EVP_MAX_MD_SIZE];
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    bool ok = ctx && EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) == 1;
    size_t n;
    while (ok && (n = fread(block, 1, sizeof(block), file)))
        ok = EVP_DigestUpdate(ctx, block, n) == 1;
    ok = ok && !ferror(file) && ftell(file) > 0 && EVP_DigestFinal_ex(ctx, digest, NULL) == 1;
    EVP_MD_CTX_free(ctx);
    fclose(file);
    if (!ok) return false;
    for (int i = 0; i < 32; i++) snprintf(hex + 2*i, 3, "%02x", digest[i]);
    return true;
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
        struct stat info;
        if (stat(child, &info)) update_log("cleanup: stat failed errno=%d", errno);
        else if (S_ISDIR(info.st_mode)) clear_stage(child, depth + 1);
        else if (unlink(child)) update_log("cleanup: unlink failed errno=%d", errno);
    }
    closedir(dir);
    if (rmdir(path)) update_log("cleanup: rmdir failed depth=%d errno=%d", depth, errno);
}

#define COMPANION "ux0:app/" UPDATE_HELPER_ID
#define RECEIPT UPDATE_ROOT ".companion"

static bool valid_metadata(const char *path, const char *id) {
    unsigned char sfo[4096];
    char version[6];
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    size_t n = fread(sfo, 1, sizeof(sfo), file);
    bool valid = feof(file) && !ferror(file) && vp_package_sfo(sfo, n, id, version);
    fclose(file);
    update_log("package: expected=%s APP_VER=%s", id, valid ? version : "invalid");
    return valid;
}

static bool companion_matches(const char *expected) {
    char actual[65];
    return valid_metadata(COMPANION "/sce_sys/param.sfo", UPDATE_HELPER_ID) &&
           file_digest(COMPANION "/eboot.bin", actual) && !strcmp(expected, actual);
}

static bool change_companion(bool install) {
    uint32_t args[] = {0x180000, UINT32_MAX, UINT32_MAX, 1, UINT32_MAX, UINT32_MAX};
    int result = -1;
    SceSysmoduleOpt output = {sizeof(output), &result, {-1, -1}};
    int rc = sceSysmoduleLoadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, sizeof(args), args, &output);
    update_log("companion: PAF rc=%#x result=%#x", (unsigned)rc, (unsigned)result);
    if (rc < 0) return false;
    rc = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
    update_log("companion: promoter load rc=%#x", (unsigned)rc);
    if (rc >= 0) {
        rc = scePromoterUtilityInit();
        update_log("companion: promoter init rc=%#x", (unsigned)rc);
        if (rc == 0) {
            rc = install ? scePromoterUtilityPromotePkgWithRif(UPDATE_HELPER_STAGE, 1)
                         : scePromoterUtilityDeletePkg(UPDATE_HELPER_ID);
            update_log("companion: %s rc=%#x", install ? "promote" : "delete", (unsigned)rc);
            scePromoterUtilityExit();
        }
        sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
    }
    SceSysmoduleOpt unload = {0};
    sceSysmoduleUnloadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, 0, NULL, &unload);
    return rc == 0;
}

/* The next release may bundle a different helper. Remember exactly what we installed. */
static void cleanup_companion(void) {
    char digest[65] = {0};
    FILE *file = fopen(RECEIPT, "rb");
    if (!file) return;
    bool valid = fread(digest, 1, sizeof(digest), file) == 64 && !ferror(file);
    fclose(file);
    if (!valid || !companion_matches(digest)) {
        update_log("companion: missing or changed; skipping deletion");
        return;
    }
    if (change_companion(false)) remove(RECEIPT);
}

static bool prepare_companion(void) {
    char expected[65];
    struct stat info;
    if (!file_digest("app0:updater.self", expected)) return false;
    if (!stat(COMPANION, &info)) {
        bool matches = companion_matches(expected);
        update_log("companion: existing title %s", matches ? "matched" : "conflict");
        return matches;
    }
    if (errno != ENOENT) {
        update_log("companion: stat failed errno=%d", errno);
        return false;
    }
    bool ok = false;
    clear_stage(UPDATE_HELPER_STAGE, 0);
    if (!vp_stage_companion() ||
        !valid_metadata(UPDATE_HELPER_STAGE "/sce_sys/param.sfo", UPDATE_HELPER_ID)) goto cleanup;
    FILE *file = fopen(RECEIPT, "wb");
    if (!file) {
        update_log("companion: receipt open failed errno=%d", errno);
        goto cleanup;
    }
    bool saved = fwrite(expected, 1, 64, file) == 64;
    if (fclose(file) || !saved) {
        update_log("companion: receipt write failed errno=%d", errno);
        remove(RECEIPT);
        goto cleanup;
    }
    if (!change_companion(true)) {
        remove(RECEIPT);
        goto cleanup;
    }
    ok = companion_matches(expected);
    update_log("companion: installed identity and binary %s", ok ? "matched" : "verification failed");
cleanup:
    clear_stage(UPDATE_HELPER_STAGE, 0);
    return ok;
}

static VpUpdateState download(void) {
    char url[256];
    uint64_t total, available;
    clear_stage(UPDATE_ROOT, 0);
    remove(UPDATE_VPK);
    int rc = sceAppMgrGetDevInfo("ux0:", &total, &available);
    if (rc < 0) {
        update_log("storage query failed rc=%#x", (unsigned)rc);
        return VP_UPDATE_ERROR;
    }
    unsigned long long required = release.size + release.expanded + 8ULL*1024*1024;
    update_log("storage available=%llu required=%llu expected_vpk=%u", (unsigned long long)available, required, release.size);
    if (available < required) return VP_UPDATE_SPACE;
    snprintf(url, sizeof(url), RELEASES "download/%s/VitaShelfLauncher-%s.vpk", release.tag, release.tag);
    Transfer t = {fopen(UPDATE_VPK, "wb"), 0, release.size};
    if (!t.file) {
        update_log("VPK open failed errno=%d", errno);
        return VP_UPDATE_ERROR;
    }
    bool ok = fetch(url, &t);
    if (fclose(t.file)) {
        update_log("VPK close failed errno=%d", errno);
        ok = false;
    }
    if (ok && t.used != release.size) {
        update_log("VPK size mismatch actual=%lu expected=%u", (unsigned long)t.used, release.size);
        ok = false;
    }
    if (ok) {
        char digest[65];
        ok = file_digest(UPDATE_VPK, digest) && !strcmp(digest, release.digest);
        update_log("SHA256 verification %s", ok ? "passed" : "failed");
    }
    if (ok) {
        ok = vp_stage_update() && valid_metadata(UPDATE_ROOT "/sce_sys/param.sfo", "VSHELF001");
        update_log("staging %s", ok ? "passed" : "failed");
    }
    remove(UPDATE_VPK);
    if (ok) ok = prepare_companion();
    if (!ok) clear_stage(UPDATE_ROOT, 0);
    return ok ? VP_UPDATE_READY : VP_UPDATE_ERROR;
}

static void *worker(void *install) {
    update_log("worker started: %s; %s", install ? "download" : "check", curl_version());
    if (install) result = download();
    else {
        Transfer t = {NULL, 0, sizeof(manifest)-1};
        if (fetch(RELEASES "latest/download/update.txt", &t)) {
            manifest[t.used] = '\0';
            check_status = vp_update_parse(&release, current, manifest);
            if (release.invalid_field) update_log("manifest rejected field=%s", release.invalid_field);
            else update_log("installed=%s remote=%s result=%s", current, release.tag,
                            check_status == VP_RELEASE_NEW ? "new" : "current");
        } else update_log("manifest fetch failed");
        if (check_status == VP_RELEASE_NEW) {
            result = remove(UPDATE_FAILED) == 0 ? VP_UPDATE_ERROR : VP_UPDATE_OFFER;
            if (result == VP_UPDATE_ERROR) update_log("previous install failure marker found");
        }
    }
    running = false;
    return NULL;
}

static void start(bool install) {
    pthread_t thread;
    if (!install) check_status = VP_RELEASE_INVALID;
    running = true;
    percent = 0;
    int rc = pthread_create(&thread, NULL, worker, install ? &release : NULL);
    if (!rc) pthread_detach(thread);
    else {
        update_log("pthread_create failed rc=%d install=%d", rc, install);
        if (install) result = VP_UPDATE_ERROR;
        running = false;
    }
}

const char *vp_update_init(void) {
    (void)remove(UPDATE_PENDING);
    cleanup_companion();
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
    if (!file) {
        update_log("startup: release.txt open failed errno=%d", errno);
        return VP_APP_VERSION;
    }
    size_t n = fread(current, 1, sizeof(current), file);
    if (ferror(file)) update_log("release.txt read failed errno=%d", errno);
    fclose(file);
    if (!n || n == sizeof(current)) {
        update_log("invalid release.txt length=%lu", (unsigned long)n);
        current[0] = '\0';
        return VP_APP_VERSION;
    }
    update_log("startup check installed=%.*s", (int)strspn(current, "v0123456789."), current);
    start(false);
    return current;
#endif
}

bool vp_update_idle(void) { return !running; }

void vp_update_check(VpUpdateView *view) {
    if (view->checking || view->state) return;
    view->checking = true;
    if (running || result) {
        update_log("settings: joining startup check or pending offer");
        return;
    }
    update_log("settings check installed=%.*s", (int)strspn(current, "v0123456789."), current);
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
            FILE *pending = fopen(UPDATE_PENDING, "wb");
            if (pending && !fclose(pending)) {
                update_log("launching " UPDATE_HELPER_ID);
                int rc = sceAppMgrLaunchAppByUri(0xfffff, "psgm:play?titleid=" UPDATE_HELPER_ID);
                update_log("companion launch rc=%#x", (unsigned)rc);
                if (rc >= 0) sceKernelExitProcess(0);
            } else update_log("handoff marker failed errno=%d", errno);
            (void)remove(UPDATE_PENDING);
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
