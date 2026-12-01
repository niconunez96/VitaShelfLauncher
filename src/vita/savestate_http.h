#ifndef VP_SAVESTATE_HTTP_H
#define VP_SAVESTATE_HTTP_H

#include "vitashelflauncher.h"

/* Caller initializes libcurl globally and runs these blocking, thread-agnostic
 * operations off the UI thread. No diagnostics, connection caches or UI state
 * are shared. Errors are fixed English translation keys, never remote text.
 * URLs must stay within config's HTTP(S) origin and base path. No redirects or
 * retries are performed. TLS verification is always enabled.
 */

/* Complete HTTP status, including non-2xx, or zero on invalid input, transport
 * failure or truncation. Capacity includes the NUL terminator. On zero the
 * response is cleared. Parsing list metadata remains the caller's job. */
long vp_states_http_json(const VpRommConfig *config, const char *url,
                         char *response, size_t capacity,
                         char *error, size_t error_capacity);

/* Creates staging exclusively; never opens or removes an existing file. Only a
 * nonempty, complete 2xx body of at most max_bytes is retained. All failures
 * after creation remove this request's staging file, not a final destination.
 * Caller owns freshness checks, promotion and any eventual overwrite. */
bool vp_states_http_download(const VpRommConfig *config, const char *url,
                             const char *staging, size_t max_bytes,
                             char *error, size_t error_capacity);

/* POST stateFile (1..64 MiB) and optional screenshotFile (PNG, 1..4 MiB), from
 * regular files. PNG header/end markers are checked; the caller validates image
 * dimensions/decodability. No filesystem names are sent: remote_filename is
 * required and the screenshot shares its stem. Files stream from open handles;
 * read errors or premature EOF abort, not successful EOF. A true result requires
 * 2xx and complete, nonempty bounded JSON (nesting at most 16); schema/core
 * validation remains the caller's job. Failed uploads are never retried here. */
bool vp_states_http_upload(const VpRommConfig *config, const char *url,
                           const char *source, const char *remote_filename,
                           const char *preview, char *response, size_t capacity,
                            char *error, size_t error_capacity);
/* Same transport guarantees, with saveFile and no screenshot attachment. */
bool vp_saves_http_upload(const VpRommConfig *config, const char *url,
                           const char *source, const char *remote_filename,
                           char *response, size_t capacity, char *error, size_t error_capacity);

/* PUT an existing entry's bytes in place. RomM ignores the multipart state/save
 * filename for the content and keeps the stored file name and emulator; the
 * name here only seeds the optional screenshot stem. Same limits and 2xx JSON
 * contract as the POST uploads. No retries. */
bool vp_states_http_update(const VpRommConfig *config, const char *url,
                           const char *source, const char *remote_filename,
                           const char *preview, char *response, size_t capacity,
                           char *error, size_t error_capacity);
bool vp_saves_http_update(const VpRommConfig *config, const char *url,
                          const char *source, const char *remote_filename,
                          char *response, size_t capacity, char *error, size_t error_capacity);

#endif
