#ifndef VITASHELF_I18N_H
#define VITASHELF_I18N_H

#include <stdbool.h>
#include <stddef.h>

/* VP_LANG_NONE means no choice has been persisted yet. */
typedef enum {
    VP_LANG_NONE = -1,
    VP_LANG_ES = 0,
    VP_LANG_EN = 1,
    VP_LANG_COUNT = 2
} VpLanguage;

bool vp_language_parse(const char *value, VpLanguage *language);
const char *vp_language_code(VpLanguage language);
const char *vp_language_label(VpLanguage language);
void vp_language_set(VpLanguage language);
VpLanguage vp_language_current(void);
bool vp_language_configured(void);

/* The source string is the Spanish UI literal. It is returned unchanged in
 * Spanish mode and when no translation is registered. */
const char *vp_tr(const char *source);
const char *vp_tr_lookup(const char *source);
size_t vp_tr_entry_count(void);
const char *vp_tr_entry_source(size_t index);
const char *vp_tr_entry_english(size_t index);

#endif
