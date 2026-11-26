/* Language table: every text exists in both languages, printf conversions match
 * between English and Spanish, and the language selection rules work. */
#include <stdio.h>
#include <string.h>

#include "common/pbr_i18n.h"

static int g_fail;
#define CHECK(c)                                                         \
  do {                                                                   \
    if (!(c)) {                                                          \
      printf("FAIL line %d: %s\n", __LINE__, #c);                        \
      g_fail++;                                                          \
    }                                                                    \
  } while (0)

/* Conversion letters of a format string, in order ("%d%s" -> "ds"); "%%" skipped. */
static void conversions(const char *s, char *out, size_t n)
{
  size_t k = 0;
  for (; *s; s++) {
    if (*s != '%') continue;
    s++;
    if (*s == '%') continue;
    while (*s && strchr("-+ #0123456789.lhz", *s)) s++;
    if (k + 1 < n) out[k++] = *s;
    if (!*s) break;
  }
  out[k] = 0;
}

static void write_file(const char *path, const char *text)
{
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
}

int main(int argc, char **argv)
{
  char app[600], fw[600];
  const char *dir = argc > 1 ? argv[1] : ".";
  PbrLang l;
  int i;

  for (i = 0; i < PBR_S_COUNT; i++) {
    char en_conv[32], es_conv[32];
    const char *en, *es;
    pbr_i18n_set(PBR_LANG_EN);
    en = pbr_tr((PbrStr)i);
    conversions(en, en_conv, sizeof en_conv);
    pbr_i18n_set(PBR_LANG_ES);
    es = pbr_tr((PbrStr)i);
    conversions(es, es_conv, sizeof es_conv);
    if (!en[0] || !es[0] || strcmp(en_conv, es_conv) != 0) {
      printf("FAIL string %d: empty or conversions differ (%s | %s)\n", i, en_conv, es_conv);
      g_fail++;
    }
  }

  pbr_i18n_set(PBR_LANG_EN);
  CHECK(strcmp(pbr_tr(PBR_S_BTN_CREATE_RECAP), "Create recap") == 0);
  pbr_i18n_set(PBR_LANG_ES);
  CHECK(strcmp(pbr_tr(PBR_S_BTN_CREATE_RECAP), "Crear resumen") == 0);

  CHECK(pbr_i18n_parse("es", &l) && l == PBR_LANG_ES);
  CHECK(pbr_i18n_parse("ES_es", &l) && l == PBR_LANG_ES);
  CHECK(pbr_i18n_parse("en-GB", &l) && l == PBR_LANG_EN);
  CHECK(!pbr_i18n_parse("auto", &l));
  CHECK(!pbr_i18n_parse("fr", &l));

  /* Selection: config.txt wins; "auto"/missing falls back to the firmware; then English. */
  snprintf(app, sizeof app, "%s/i18n_app.txt", dir);
  snprintf(fw, sizeof fw, "%s/i18n_fw.cfg", dir);
  write_file(fw, "timezone=Europe/Madrid\nlanguage=es\n");

  write_file(app, "# comment\nlanguage = en\n");
  pbr_i18n_init(app, fw);
  CHECK(pbr_i18n_get() == PBR_LANG_EN);

  write_file(app, "language=es\n");
  pbr_i18n_set(PBR_LANG_EN);
  pbr_i18n_init(app, NULL);
  CHECK(pbr_i18n_get() == PBR_LANG_ES);

  write_file(app, "language=auto\n");
  pbr_i18n_init(app, fw);
  CHECK(pbr_i18n_get() == PBR_LANG_ES);

  write_file(app, "api_key=\n#language=en\n");
  write_file(fw, "language=en\n");
  pbr_i18n_init(app, fw);
  CHECK(pbr_i18n_get() == PBR_LANG_EN);

  write_file(fw, "language=fr\n");
  pbr_i18n_init(app, fw);
  CHECK(pbr_i18n_get() == PBR_LANG_EN);

  pbr_i18n_init("/nonexistent/a", "/nonexistent/b");
  CHECK(pbr_i18n_get() == PBR_LANG_EN);

  remove(app);
  remove(fw);
  if (g_fail) printf("i18n: %d failure(s)\n", g_fail);
  else printf("i18n: all ok\n");
  return g_fail ? 1 : 0;
}
