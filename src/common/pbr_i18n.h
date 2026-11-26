#ifndef PBR_I18N_H
#define PBR_I18N_H

/* Texts shown to the user, in English and Spanish (src/common/pbr_i18n_strings.def).
 * English is the default until pbr_i18n_init() / pbr_i18n_set() say otherwise. */

typedef enum { PBR_LANG_EN = 0, PBR_LANG_ES = 1 } PbrLang;

typedef enum {
#define X(id, en, es) PBR_S_##id,
#include "common/pbr_i18n_strings.def"
#undef X
  PBR_S_COUNT
} PbrStr;

void pbr_i18n_set(PbrLang lang);
PbrLang pbr_i18n_get(void);

/* "en", "es" (also "english", "spanish", "español", "es_ES", "es-MX"...).
 * Returns 1 and sets *lang when recognised. */
int pbr_i18n_parse(const char *code, PbrLang *lang);

/* Chooses the language: `language=en|es|auto` in the StoryBack config file wins;
 * with `auto` (or no line) the reader's own language is used (`language=` in the
 * firmware's global.cfg); otherwise English. Either path may be NULL. */
void pbr_i18n_init(const char *app_config_path, const char *firmware_config_path);

/* The text in the current language (never NULL). */
const char *pbr_tr(PbrStr id);

#endif
