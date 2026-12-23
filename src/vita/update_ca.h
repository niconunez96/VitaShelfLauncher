#pragma once
#include "update_log.h"
#include <curl/curl.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>

/* Stream from Vita stdio. Never attach a partially imported store. */
static CURLcode update_read_ca(FILE *file, X509_STORE *store) {
    unsigned loaded = 0;
    for (;;) {
        ERR_clear_error();
        X509 *cert = PEM_read_X509(file, NULL, NULL, NULL);
        int added = cert && X509_STORE_add_cert(store, cert) == 1;
        X509_free(cert);
        if (added) {
            loaded++;
            continue;
        }
        unsigned long code = ERR_get_error();
        int oom = ERR_GET_REASON(code) == ERR_R_MALLOC_FAILURE;
        unsigned long extra;
        while ((extra = ERR_get_error())) {
            if (ERR_GET_REASON(extra) == ERR_R_MALLOC_FAILURE) oom = 1;
        }
        if (!oom && loaded && feof(file) && !ferror(file) &&
            ERR_GET_LIB(code) == ERR_LIB_PEM && ERR_GET_REASON(code) == PEM_R_NO_START_LINE) {
            update_log("CA imported=%u skipped=0", loaded);
            return CURLE_OK;
        }
        update_log("CA failed index=%u error=%lx oom=%d io=%d", loaded + 1, code, oom, ferror(file));
        return oom ? CURLE_OUT_OF_MEMORY : CURLE_SSL_CACERT_BADFILE;
    }
}

/* Each redirect's TLS context owns a reference until curl releases it. */
static CURLcode update_import_ca(CURL *curl, void *context, void *data) {
    (void)curl;
    if (!X509_STORE_up_ref(data)) return CURLE_OUT_OF_MEMORY;
    SSL_CTX_set_cert_store(context, data);
    return CURLE_OK;
}
