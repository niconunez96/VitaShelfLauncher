#include "update_install.h"
#include "update_log.h"
#include "vita_titles.h"
#include <psp2/appmgr.h>
#include <psp2/promoterutil.h>
#include <psp2/sysmodule.h>
#include <stdint.h>
#include <stdio.h>

static bool check_package(const char *path, const char *expected) {
    static unsigned char sfo[4096];
    char version[6];
    FILE *file = fopen(path, "rb");
    if (!file) {
        update_log("helper: SFO open failed errno=%d", errno);
        return false;
    }
    size_t n = fread(sfo, 1, sizeof(sfo), file);
    bool complete = feof(file) && !ferror(file);
    fclose(file);
    if (!complete || !vp_package_sfo(sfo, n, expected, version)) {
        update_log("helper: invalid SFO expected=%s bytes=%lu", expected, (unsigned long)n);
        return false;
    }
    update_log("helper: title_id=%s APP_VER=%s", expected, version);
    return true;
}

static bool install(void) {
    if (!check_package(UPDATE_ROOT "/sce_sys/param.sfo", "VSHELF001")) return false;

    /* Promoter needs PAF even though this helper has no UI. */
    uint32_t args[] = {0x180000, UINT32_MAX, UINT32_MAX, 1, UINT32_MAX, UINT32_MAX};
    int result = -1;
    SceSysmoduleOpt output = {sizeof(output), &result, {-1, -1}};
    int rc = sceSysmoduleLoadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, sizeof(args), args, &output);
    update_log("helper: PAF rc=%#x result=%#x", (unsigned)rc, (unsigned)result);
    if (rc < 0) return false;
    rc = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
    update_log("helper: promoter load rc=%#x", (unsigned)rc);
    if (rc < 0) return false;
    rc = scePromoterUtilityInit();
    update_log("helper: promoter init rc=%#x", (unsigned)rc);
    if (rc < 0) return false;
    time_t started = time(NULL);
    update_log("helper: promoting " UPDATE_ROOT);
    result = scePromoterUtilityPromotePkgWithRif(UPDATE_ROOT, 1);
    update_log("helper: promote rc=%#x elapsed_s=%lld", (unsigned)result, (long long)(time(NULL)-started));
    update_log("helper: promoter exit rc=%#x", (unsigned)scePromoterUtilityExit());
    update_log("helper: promoter unload rc=%#x", (unsigned)sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL));
    return result == 0;
}

int main(void) {
    if (!check_package("app0:sce_sys/param.sfo", UPDATE_HELPER_ID) || remove(UPDATE_PENDING)) {
        update_log("helper: no valid handoff");
        return 1;
    }
    if (!install()) {
        FILE *marker = fopen(UPDATE_FAILED, "wb");
        if (marker) fclose(marker);
        else update_log("helper: failure marker errno=%d", errno);
    }
    update_log("helper: relaunching VSHELF001");
    int rc = sceAppMgrLaunchAppByUri(0xfffff, "psgm:play?titleid=VSHELF001");
    update_log("helper: relaunch rc=%#x", (unsigned)rc);
    return rc;
}
