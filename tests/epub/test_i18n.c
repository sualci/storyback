/* Language tables: every language has every text, printf conversions match the
 * English ones, short labels stay short, and the language selection rules work. */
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

static const char *const LANG_NAME[PBR_LANG_COUNT] = {"en", "es", "de", "fr", "it", "pl"};

/* Conversions of a format string, in order, with their length modifiers
 * ("%d of %ld: %s" -> "d ld s "): "%d" where English has "%ld" is an error too.
 * Flags, width and precision are skipped; "%%" is not a conversion. */
static void conversions(const char *s, char *out, size_t n)
{
  size_t k = 0;
  for (; *s; s++) {
    if (*s != '%') continue;
    s++;
    if (*s == '%') continue;
    while (*s && strchr("-+ #0123456789.*", *s)) s++;
    while (*s && strchr("hlLqjzt", *s)) {
      if (k + 1 < n) out[k++] = *s;
      s++;
    }
    if (k + 2 < n && *s) {
      out[k++] = *s;
      out[k++] = ' ';
    }
    if (!*s) break;
  }
  out[k] = 0;
}

/* Characters (UTF-8 code points) in s. */
static size_t utf8_chars(const char *s)
{
  size_t n = 0;
  for (; *s; s++)
    if (((unsigned char)*s & 0xC0) != 0x80) n++;
  return n;
}

static void write_file(const char *path, const char *text)
{
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
}

/* Every language has a non-empty text for every ID, with the conversions of the English one. */
static void check_tables(void)
{
  int l, i;
  for (l = 0; l < PBR_LANG_COUNT; l++) {
    for (i = 0; i < PBR_S_COUNT; i++) {
      char en_conv[64], conv[64];
      const char *en = pbr_i18n_text(PBR_LANG_EN, (PbrStr)i);
      const char *t = pbr_i18n_text((PbrLang)l, (PbrStr)i);
      if (!en || !en[0] || !t || !t[0]) {
        printf("FAIL %s string %d: missing or empty\n", LANG_NAME[l], i);
        g_fail++;
        continue;
      }
      conversions(en, en_conv, sizeof en_conv);
      conversions(t, conv, sizeof conv);
      if (strcmp(en_conv, conv) != 0) {
        printf("FAIL %s string %d: conversions differ from English (%s | %s)\n", LANG_NAME[l], i, en_conv, conv);
        g_fail++;
      }
    }
  }
}

/* The buttons in the recap's title row take at most half its width and the
 * heading next to them is cut short, so they stay as short as the longest
 * label checked on the reader ("Cancelar actualización", 22 characters). */
static void check_title_row_buttons(void)
{
  static const PbrStr ids[] = {PBR_S_BTN_UPDATE_RECAP, PBR_S_BTN_CANCEL_UPDATE};
  int l;
  size_t i;
  for (l = 0; l < PBR_LANG_COUNT; l++) {
    for (i = 0; i < sizeof ids / sizeof ids[0]; i++) {
      const char *t = pbr_i18n_text((PbrLang)l, ids[i]);
      if (t && utf8_chars(t) > 22) {
        printf("FAIL %s: button label too long: %s\n", LANG_NAME[l], t);
        g_fail++;
      }
    }
  }
}

/* What pbr_tr() shows: the current language, English for anything unknown. */
static void check_fallback(void)
{
  static const char *const create[PBR_LANG_COUNT] = {"Create recap",        "Crear resumen",  "Rückblick erstellen",
                                                     "Créer le résumé",     "Crea riassunto", "Utwórz streszczenie"};
  int l;
  for (l = 0; l < PBR_LANG_COUNT; l++) {
    pbr_i18n_set((PbrLang)l);
    CHECK(pbr_i18n_get() == (PbrLang)l);
    CHECK(strcmp(pbr_tr(PBR_S_BTN_CREATE_RECAP), create[l]) == 0);
  }

  pbr_i18n_set(PBR_LANG_DE);
  pbr_i18n_set((PbrLang)PBR_LANG_COUNT); /* not a language: English */
  CHECK(pbr_i18n_get() == PBR_LANG_EN);
  CHECK(strcmp(pbr_tr(PBR_S_BTN_CREATE_RECAP), "Create recap") == 0);
  CHECK(strcmp(pbr_tr(PBR_S_COUNT), "") == 0);
  CHECK(pbr_i18n_text((PbrLang)PBR_LANG_COUNT, PBR_S_BTN_CREATE_RECAP) == NULL);
  CHECK(pbr_i18n_text(PBR_LANG_FR, PBR_S_COUNT) == NULL);
}

static void check_parse(void)
{
  static const struct {
    const char *value;
    PbrLang lang;
  } ok[] = {
    {"en", PBR_LANG_EN},      {"en-GB", PBR_LANG_EN},    {"English", PBR_LANG_EN},  {"es", PBR_LANG_ES},
    {"ES_es", PBR_LANG_ES},   {"Español", PBR_LANG_ES},  {"spanish", PBR_LANG_ES},  {"de", PBR_LANG_DE},
    {"de_AT", PBR_LANG_DE},   {"Deutsch", PBR_LANG_DE},  {"german", PBR_LANG_DE},   {"fr", PBR_LANG_FR},
    {"fr-CA", PBR_LANG_FR},   {"français", PBR_LANG_FR}, {"French", PBR_LANG_FR},   {"it", PBR_LANG_IT},
    {" it_CH", PBR_LANG_IT},  {"Italiano", PBR_LANG_IT}, {"italian", PBR_LANG_IT},  {"pl", PBR_LANG_PL},
    {"PL_pl", PBR_LANG_PL},   {"polski", PBR_LANG_PL},   {"Polish", PBR_LANG_PL},
  };
  /* "auto" and languages StoryBack does not have; "default" must not be read as "de". */
  static const char *const bad[] = {"auto", "", "ru", "pt", "nl", "default", "items", "plain", "e"};
  PbrLang l;
  size_t i;

  for (i = 0; i < sizeof ok / sizeof ok[0]; i++) {
    l = PBR_LANG_COUNT;
    if (!pbr_i18n_parse(ok[i].value, &l) || l != ok[i].lang) {
      printf("FAIL parse \"%s\"\n", ok[i].value);
      g_fail++;
    }
  }
  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (pbr_i18n_parse(bad[i], &l)) {
      printf("FAIL parse \"%s\" should not be recognised\n", bad[i]);
      g_fail++;
    }
  }
  CHECK(!pbr_i18n_parse(NULL, &l));
}

/* Selection: config.txt wins; "auto"/missing falls back to the firmware; then English. */
static void check_init(const char *dir)
{
  char app[600], fw[600], line[64];
  int l;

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

  /* Each language, chosen in config.txt and taken from the reader's global.cfg. */
  for (l = 0; l < PBR_LANG_COUNT; l++) {
    snprintf(line, sizeof line, "language=%s\n", LANG_NAME[l]);
    write_file(app, line);
    write_file(fw, "language=es\n");
    pbr_i18n_init(app, fw);
    if (pbr_i18n_get() != (PbrLang)l) {
      printf("FAIL config.txt language=%s\n", LANG_NAME[l]);
      g_fail++;
    }
    write_file(app, "language=auto\n");
    write_file(fw, line);
    pbr_i18n_init(app, fw);
    if (pbr_i18n_get() != (PbrLang)l) {
      printf("FAIL global.cfg language=%s\n", LANG_NAME[l]);
      g_fail++;
    }
  }

  write_file(app, "api_key=\n#language=de\n");
  write_file(fw, "language=en\n");
  pbr_i18n_init(app, fw);
  CHECK(pbr_i18n_get() == PBR_LANG_EN);

  /* A reader language StoryBack does not have: English. */
  write_file(fw, "language=ru\n");
  pbr_i18n_set(PBR_LANG_PL);
  pbr_i18n_init(app, fw);
  CHECK(pbr_i18n_get() == PBR_LANG_EN);

  pbr_i18n_init("/nonexistent/a", "/nonexistent/b");
  CHECK(pbr_i18n_get() == PBR_LANG_EN);

  remove(app);
  remove(fw);
}

int main(int argc, char **argv)
{
  check_tables();
  check_title_row_buttons();
  check_fallback();
  check_parse();
  check_init(argc > 1 ? argv[1] : ".");
  if (g_fail) printf("i18n: %d failure(s)\n", g_fail);
  else printf("i18n: all ok\n");
  return g_fail ? 1 : 0;
}
