#ifndef PBR_I18N_H
#define PBR_I18N_H

/* Texts shown to the user. src/common/pbr_i18n_strings.def lists every text in
 * English; each other language has its own pbr_i18n_<code>.def, and any text
 * it leaves out is shown in English. English is the default until
 * pbr_i18n_init() / pbr_i18n_set() say otherwise. */

typedef enum {
  PBR_LANG_EN = 0,
  PBR_LANG_ES,
  PBR_LANG_DE,
  PBR_LANG_FR,
  PBR_LANG_IT,
  PBR_LANG_PL,
  PBR_LANG_COUNT
} PbrLang;

typedef enum {
#define X(id, en) PBR_S_##id,
#include "common/pbr_i18n_strings.def"
#undef X
  PBR_S_COUNT
} PbrStr;

/* An unknown value selects English. */
void pbr_i18n_set(PbrLang lang);
PbrLang pbr_i18n_get(void);

/* "en", "es", "de", "fr", "it", "pl" (the codes the reader's firmware writes),
 * also with a region ("es_ES", "de-AT"...) or as the language's name in English
 * or in that language ("spanish", "Deutsch", "français", "polski"...). Only
 * the whole first word counts: "default" is not "de". Returns 1 and sets *lang
 * when recognised. */
int pbr_i18n_parse(const char *code, PbrLang *lang);

/* Chooses the language: `language=en|es|de|fr|it|pl|auto` in the StoryBack
 * config file wins; with `auto` (or no line) the reader's own language is used
 * (`language=` in the firmware's global.cfg); otherwise English. Either path
 * may be NULL. */
void pbr_i18n_init(const char *app_config_path, const char *firmware_config_path);

/* The text in the current language, or in English if that language has none
 * (never NULL). */
const char *pbr_tr(PbrStr id);

/* The text of `id` in `lang` exactly as translated: NULL if that language has
 * no text for it, or if `lang` or `id` is out of range. For tests. */
const char *pbr_i18n_text(PbrLang lang, PbrStr id);

#endif
