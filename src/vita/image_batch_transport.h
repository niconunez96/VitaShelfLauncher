#ifndef VP_IMAGE_BATCH_TRANSPORT_H
#define VP_IMAGE_BATCH_TRANSPORT_H
#include "image_batch.h"
#include "vitashelflauncher.h"
typedef struct { long status; char content_type[160], retry_after[64]; } VpBatchHttpResult;
typedef struct { bool unsupported; } VpImageBatchTransport;
typedef struct {
    bool (*stage)(const VpImageTransform *image, const char *path, void *context);
    bool (*post)(const char *url, const char *token, const char *type, const char *upload,
                 const char *output, VpBatchHttpResult *result, void *context);
    void (*retry)(unsigned status, const char *retry_after, void *context);
    void *context;
    bool (*cancelled)(void *context);
} VpImageBatchIO;
void vp_image_batch_run(VpImageTransform *images, size_t count, const char *service,
                        VpImageBatchTransport *state, const VpImageBatchIO *io);
#endif
