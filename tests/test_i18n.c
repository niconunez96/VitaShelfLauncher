#include "i18n.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static size_t specifiers(const char *text, char output[32][24]) {
    size_t count = 0;
    const char *p = text;
    while (*p) {
        if (*p++ != '%') continue;
        if (*p == '%') { p++; continue; }
        {
            char spec[24];
            size_t n = 0;
            spec[n++] = '%';
            while (*p && n < sizeof(spec) - 1) {
                char c = *p++;
                spec[n++] = c;
                if (strchr("diouxXeEfFgGaAcspn", c) != NULL) break;
            }
            spec[n] = '\0';
            assert(count < 32);
            memcpy(output[count++], spec, n + 1);
        }
    }
    return count;
}

int main(void) {
    VpLanguage language;
    size_t i, j;
    assert(vp_language_current() == VP_LANG_NONE);
    assert(!vp_language_configured());
    assert(vp_language_parse("es", &language) && language == VP_LANG_ES);
    assert(vp_language_parse("en", &language) && language == VP_LANG_EN);
    assert(!vp_language_parse("EN", &language));
    assert(!vp_language_parse("", &language));
    assert(!vp_language_parse(NULL, &language));
    assert(!strcmp(vp_language_code(VP_LANG_ES), "es"));
    assert(!strcmp(vp_language_code(VP_LANG_EN), "en"));
    assert(!strcmp(vp_language_label(VP_LANG_ES), "Español"));
    assert(!strcmp(vp_language_label(VP_LANG_EN), "English"));

    assert(vp_tr_entry_count() > 150);
    for (i = 0; i < vp_tr_entry_count(); i++) {
        const char *source = vp_tr_entry_source(i);
        const char *english = vp_tr_entry_english(i);
        char a[32][24], b[32][24];
        size_t count_a, count_b;
        assert(source && *source);
        assert(english && *english);
        for (j = i + 1; j < vp_tr_entry_count(); j++)
            assert(strcmp(source, vp_tr_entry_source(j)) != 0);
        count_a = specifiers(source, a);
        count_b = specifiers(english, b);
        assert(count_a == count_b);
        for (j = 0; j < count_a; j++) assert(!strcmp(a[j], b[j]));
    }

    vp_language_set(VP_LANG_EN);
    assert(vp_language_configured());
    assert(!strcmp(vp_tr("Biblioteca"), "Library"));
    assert(!strcmp(vp_tr("Ajustes"), "Settings"));
    assert(!strcmp(vp_tr("En esta Vita — partida del juego"), "On this Vita — in-game save"));
    assert(!strcmp(vp_tr("En esta Vita — estados"), "On this Vita — snapshots"));
    assert(!strcmp(vp_tr("Guarda y cierra el juego antes de transferir."),
                   "Save and close the game before transferring."));
    assert(!strcmp(vp_tr("Descarga finalizada: %.120s"), "Download finished: %.120s"));
    assert(!strcmp(vp_tr("Núcleo distinto: puede que no cargue. ¿Descargar de todos modos?"),
                   "Different core: it may not load. Download anyway?"));
    assert(!strcmp(vp_tr("untranslated literal"), "untranslated literal"));
    assert(vp_tr_lookup("Biblioteca") && !vp_tr_lookup("untranslated literal"));

    vp_language_set(VP_LANG_ES);
    assert(vp_language_configured());
    assert(!strcmp(vp_tr("Biblioteca"), "Biblioteca"));
    assert(!strcmp(vp_tr("Ajustes"), "Ajustes"));

    vp_language_set(VP_LANG_NONE);
    assert(!vp_language_configured());
    assert(!strcmp(vp_tr("Biblioteca"), "Biblioteca"));
    puts("Bilingual text catalog, language state and format contracts: PASS");
    return 0;
}
