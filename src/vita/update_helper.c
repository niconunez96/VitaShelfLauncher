#include "update_install.h"
#include "update_log.h"
#include "vita_titles.h"
#include <psp2/appmgr.h>
#include <psp2/promoterutil.h>
#include <psp2/sysmodule.h>
#include <stdint.h>
#include <stdio.h>

static bool install(void) {
    static unsigned char sfo[4096];
    FILE *file = fopen(UPDATE_ROOT "/sce_sys/param.sfo", "rb");
    if (!file) {
        update_log("helper: SFO open failed errno=%d", errno);
        return false;
    }
    size_t n = fread(sfo, 1, sizeof(sfo), file);
    fclose(file);
    if (!vp_launcher_sfo(sfo, n)) {
        update_log("helper: invalid SFO bytes=%lu", (unsigned long)n);
        return false;
    }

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
    result = scePromoterUtilityPromotePkgWithRif(UPDATE_ROOT, 1);
    update_log("helper: promote rc=%#x", (unsigned)result);
    scePromoterUtilityExit();
    sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
    return result == 0;
}

int main(void) {
    if (!install()) {
        FILE *marker = fopen(UPDATE_FAILED, "wb");
        if (marker) fclose(marker);
    }
    return sceAppMgrLaunchAppByUri(0xfffff, "psgm:play?titleid=VSHELF001");
}
