#ifndef VP_IMAGE_BATCH_TRANSPORT_H
#define VP_IMAGE_BATCH_TRANSPORT_H
#include "image_batch.h"
#include "vitashelflauncher.h"
#include <stdint.h>
typedef struct {
    long status;
    char content_type[160], retry_after[64];
    bool server_timing_present;
    double server_stage_ms, server_process_ms;
} VpBatchHttpResult;
typedef struct {
    size_t staged, posts, parts, ready;
    uint64_t stage_us, prepare_us, publish_us;
} VpImageBatchMetrics;
typedef struct { bool unsupported; VpImageBatchMetrics metrics; } VpImageBatchTransport;
typedef struct {
    bool (*stage)(const VpImageTransform *image, const char *path, void *context);
    bool (*post)(const char *url, const char *token, const char *type, const char *upload,
                 const char *output, VpBatchHttpResult *result, void *context);
    void (*retry)(unsigned status, const char *retry_after, void *context);
    void *context;
    bool (*cancelled)(void *context);
    /* Upload staged files directly, without probing or constructing a batch. */
    bool single_only;
    uint64_t (*clock_us)(void *context);
} VpImageBatchIO;
void vp_image_batch_run(VpImageTransform *images, size_t count, const char *service,
                        VpImageBatchTransport *state, const VpImageBatchIO *io);
#endif
