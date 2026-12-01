#ifndef VP_IMAGE_BATCH_H
#define VP_IMAGE_BATCH_H
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#define VP_IMAGE_BATCH_MAX 6U
#define VP_IMAGE_BATCH_SOURCE_MAX (8U * 1024U * 1024U)
#define VP_IMAGE_BATCH_OUTPUT_MAX (4U * 1024U * 1024U)
#define VP_IMAGE_BATCH_RESPONSE_MAX (25U * 1024U * 1024U)
typedef struct { FILE *file; unsigned width, height; bool background; } VpImageBatchFile;
typedef struct { unsigned status; long offset; size_t length; char retry_after[64]; } VpImageBatchResult;
bool vp_image_batch_endpoint(const char *single, char *out, size_t capacity);
bool vp_image_batch_boundary(const char *type, char *out, size_t capacity);
/* Select a delimiter absent from every staged binary source; leaves files seekable. */
bool vp_image_batch_select_boundary(VpImageBatchFile *files, size_t count, char *out, size_t capacity);
bool vp_image_batch_write(FILE *out, const char *boundary, VpImageBatchFile *files, size_t count);
/* Validate the entire envelope before callers may publish any body by local ID. */
bool vp_image_batch_parse(FILE *in, const char *boundary, size_t count, VpImageBatchResult *results);
#endif
