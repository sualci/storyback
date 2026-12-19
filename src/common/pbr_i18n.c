#include "common/pbr_i18n.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* English: every ID has a text, also shown when another language has none. */
static const char *const EN[PBR_S_COUNT] = {
#define X(id, en) en,
#include "common/pbr_i18n_strings.def"
#undef X
};

/* Other languages: T(ID, "text") becomes [PBR_S_ID] = "text", so the order of
 * the lines does not matter and an ID left out stays NULL (shown in English).
 * An unknown ID does not compile, and a repeated one is a warning.
 * To add a language: write pbr_i18n_<code>.def, add its PBR_LANG_ value, its
 * table here, its entry in LANGS and its names in NAMES. */
#define T(id, text) [PBR_S_##id] = text,
static const char *const ES[PBR_S_COUNT] = {
#include "common/pbr_i18n_es.def"
};
static const char *const DE[PBR_S_COUNT] = {
#include "common/pbr_i18n_de.def"
};
static const char *const FR[PBR_S_COUNT] = {
#include "common/pbr_i18n_fr.def"
};
static const char *const IT[PBR_S_COUNT] = {
#include "common/pbr_i18n_it.def"
};
static const char *const PL[PBR_S_COUNT] = {
#include "common/pbr_i18n_pl.def"
};
#undef T

static const char *const *const LANGS[PBR_LANG_COUNT] = {
  [PBR_LANG_EN] = EN, [PBR_LANG_ES] = ES, [PBR_LANG_DE] = DE,
  [PBR_LANG_FR] = FR, [PBR_LANG_IT] = IT, [PBR_LANG_PL] = PL,
};

/* Values accepted by pbr_i18n_parse() as the first word of the value, without
 * case: the firmware's code, and the name in English and in the language. */
static const struct {
  const char *name;
  PbrLang lang;
} NAMES[] = {
  {"en", PBR_LANG_EN},      {"english", PBR_LANG_EN},  {"es", PBR_LANG_ES},       {"spanish", PBR_LANG_ES},
  {"español", PBR_LANG_ES}, {"de", PBR_LANG_DE},       {"german", PBR_LANG_DE},   {"deutsch", PBR_LANG_DE},
  {"fr", PBR_LANG_FR},      {"french", PBR_LANG_FR},   {"français", PBR_LANG_FR}, {"francais", PBR_LANG_FR},
  {"it", PBR_LANG_IT},      {"italian", PBR_LANG_IT},  {"italiano", PBR_LANG_IT}, {"pl", PBR_LANG_PL},
  {"polish", PBR_LANG_PL},  {"polski", PBR_LANG_PL},
};

static PbrLang g_lang = PBR_LANG_EN;

void pbr_i18n_set(PbrLang lang) { g_lang = (int)lang >= 0 && lang < PBR_LANG_COUNT ? lang : PBR_LANG_EN; }

PbrLang pbr_i18n_get(void) { return g_lang; }

const char *pbr_i18n_text(PbrLang lang, PbrStr id)
{
  if ((int)lang < 0 || lang >= PBR_LANG_COUNT || (int)id < 0 || id >= PBR_S_COUNT || !LANGS[lang]) return NULL;
  return LANGS[lang][id];
}

const char *pbr_tr(PbrStr id)
{
  const char *t = pbr_i18n_text(g_lang, id);
  if (t && t[0]) return t;
  t = pbr_i18n_text(PBR_LANG_EN, id);
  return t ? t : "";
}

/* The first `len` bytes of `s` equal `name`, ignoring ASCII case. */
static int word_is(const char *s, size_t len, const char *name)
{
  size_t i;
  if (strlen(name) != len) return 0;
  for (i = 0; i < len; i++)
    if (tolower((unsigned char)s[i]) != tolower((unsigned char)name[i])) return 0;
  return 1;
}

int pbr_i18n_parse(const char *code, PbrLang *lang)
{
  size_t i, len = 0;
  if (!code) return 0;
  while (*code == ' ' || *code == '\t') code++;
  /* The first word: letters, and the bytes of UTF-8 letters such as "ñ".
   * So "es_ES" and "de-AT" are "es" and "de", but "default" is not "de". */
  while (isalpha((unsigned char)code[len]) || (unsigned char)code[len] >= 0x80) len++;
  for (i = 0; i < sizeof NAMES / sizeof NAMES[0]; i++) {
    if (word_is(code, len, NAMES[i].name)) {
      *lang = NAMES[i].lang;
      return 1;
    }
  }
  return 0;
}

/* Value of the first `key=value` line (comments skipped), trimmed; 0 if absent. */
static int read_value(const char *path, const char *key, char *out, size_t n)
{
  char line[512];
  size_t klen = strlen(key);
  FILE *f;
  int found = 0;

  if (!path || !(f = fopen(path, "r"))) return 0;
  while (!found && fgets(line, sizeof line, f)) {
    char *p = line, *end;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '#' || *p == ';' || strncmp(p, key, klen) != 0) continue;
    p += klen;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '=') continue;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    end = p + strlen(p);
    while (end > p && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t')) end--;
    *end = 0;
    snprintf(out, n, "%s", p);
    found = 1;
  }
  fclose(f);
  return found;
}

void pbr_i18n_init(const char *app_config_path, const char *firmware_config_path)
{
  char v[64];
  PbrLang lang;

  g_lang = PBR_LANG_EN;
  if (read_value(app_config_path, "language", v, sizeof v) && pbr_i18n_parse(v, &lang)) {
    g_lang = lang; /* explicit choice in config.txt; "auto" or garbage falls through */
    return;
  }
  if (read_value(firmware_config_path, "language", v, sizeof v) && pbr_i18n_parse(v, &lang)) g_lang = lang;
}
