#include "common/pbr_i18n.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static const char *const TABLE[PBR_S_COUNT][2] = {
#define X(id, en, es) {en, es},
#include "common/pbr_i18n_strings.def"
#undef X
};

static PbrLang g_lang = PBR_LANG_EN;

void pbr_i18n_set(PbrLang lang) { g_lang = lang == PBR_LANG_ES ? PBR_LANG_ES : PBR_LANG_EN; }

PbrLang pbr_i18n_get(void) { return g_lang; }

const char *pbr_tr(PbrStr id)
{
  if ((int)id < 0 || id >= PBR_S_COUNT) return "";
  return TABLE[id][g_lang];
}

static int starts_with_nocase(const char *s, const char *prefix)
{
  while (*prefix) {
    if (tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) return 0;
    s++;
    prefix++;
  }
  return 1;
}

int pbr_i18n_parse(const char *code, PbrLang *lang)
{
  if (!code) return 0;
  while (*code == ' ' || *code == '\t') code++;
  if (starts_with_nocase(code, "es") || starts_with_nocase(code, "spanish") ||
      starts_with_nocase(code, "español")) {
    *lang = PBR_LANG_ES;
    return 1;
  }
  if (starts_with_nocase(code, "en") || starts_with_nocase(code, "english")) {
    *lang = PBR_LANG_EN;
    return 1;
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
