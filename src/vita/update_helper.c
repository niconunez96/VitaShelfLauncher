#include "update_install.h"
#include "vita_titles.h"
#include <psp2/appmgr.h>
#include <psp2/promoterutil.h>
#include <psp2/sysmodule.h>
#include <stdint.h>
#include <stdio.h>

static bool install(void) {
    static unsigned char sfo[4096];
    FILE *file = fopen(UPDATE_ROOT "/sce_sys/param.sfo", "rb");
    if (!file) return false;
    size_t n = fread(sfo, 1, sizeof(sfo), file);
    fclose(file);
    if (!vp_launcher_sfo(sfo, n)) return false;

    /* Promoter needs PAF even though this helper has no UI. */
    uint32_t args[] = {0x180000, UINT32_MAX, UINT32_MAX, 1, UINT32_MAX, UINT32_MAX};
    int result = -1;
    SceSysmoduleOpt output = {sizeof(output), &result, {-1, -1}};
    if (sceSysmoduleLoadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, sizeof(args), args, &output) < 0 ||
        sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL) < 0 ||
        scePromoterUtilityInit() < 0) return false;
    result = scePromoterUtilityPromotePkgWithRif(UPDATE_ROOT, 1);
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
