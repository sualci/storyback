/* Host tests for src/app/pbr_launcher (view.json registration) and the JSON
 * writer it relies on. Synthetic files only; nothing on the PC is touched
 * outside a fresh temporary folder. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app/pbr_launcher.h"
#include "common/pbr_json.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                       \
  do {                                                                    \
    g_checks++;                                                           \
    if (!(cond)) {                                                        \
      g_failures++;                                                       \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
    }                                                                     \
  } while (0)

static char g_dir[600];

static const char *path_in(const char *name)
{
  static char bufs[8][700];
  static int k = 0;
  char *b = bufs[k++ % 8];
  snprintf(b, 700, "%s/%s", g_dir, name);
  return b;
}

static void write_text(const char *path, const char *text)
{
  FILE *f = fopen(path, "wb");
  fputs(text, f);
  fclose(f);
}

/* Malloc'd file contents ("" if missing). */
static char *read_text(const char *path)
{
  FILE *f = fopen(path, "rb");
  char *buf = (char *)calloc(1, 1 << 20);
  size_t n;
  if (!f) return buf;
  n = fread(buf, 1, (1 << 20) - 1, f);
  buf[n] = 0;
  fclose(f);
  return buf;
}

static int exists(const char *path)
{
  struct stat sb;
  return stat(path, &sb) == 0;
}

static PbrJson *parse_file(const char *path)
{
  char *t = read_text(path);
  PbrJson *v = pbr_json_parse(t, strlen(t), NULL, 0);
  free(t);
  return v;
}

static const PbrLauncherEntry ENTRY = {"U_storyback", "/mnt/ext1/applications/StoryBack.app",
                                       "StoryBack", "applications/icons/storyback.bmp",
                                       "applications/icons/storyback_f.bmp"};

/* A layout like the firmware's: other apps, groups, numbers, unicode. */
static const char VIEW[] =
    "{\n"
    "  \"version\": 3,\n"
    "  \"applications\": {\n"
    "    \"U_other\": {\"path\": \"/mnt/ext1/applications/Other.app\", \"title\": \"Other\"},\n"
    "    \"library\": {\"path\": \"/ebrmain/bin/library.app\", \"title\": \"@Library\", \"weight\": 1.50}\n"
    "  },\n"
    "  \"view\": {\"groups\": [{\"name\": \"main\", \"apps\": [\"library\", \"U_other\"]},"
    " {\"apps\": []}], \"scale\": 1e2},\n"
    "  \"extra\": [true, false, null, -0.25, \"Caf\\u00e9 \\\"x\\\"\"]\n"
    "}\n";

static void test_json_roundtrip(void)
{
  PbrJson *v = pbr_json_parse(VIEW, strlen(VIEW), NULL, 0), *again;
  PbrBuf b = {0, 0, 0};
  CHECK(v != NULL);
  CHECK(pbr_json_write(&b, v));
  CHECK(strstr(b.p, "1.50") && strstr(b.p, "1e2") && strstr(b.p, "-0.25")); /* numbers verbatim */
  CHECK(strstr(b.p, "\"Caf\xC3\xA9 \\\"x\\\"\""));
  again = pbr_json_parse(b.p, b.len, NULL, 0);
  CHECK(again && again->count == v->count);
  CHECK(again && strcmp(again->keys[0], "version") == 0 && strcmp(again->keys[3], "extra") == 0);
  pbr_json_free(again);
  pbr_buf_free(&b);

  /* Editing: replace in place, append new keys, append to arrays. */
  CHECK(pbr_json_object_set(v, "version", pbr_json_new_string("4")));
  CHECK(strcmp(v->keys[0], "version") == 0 && strcmp(pbr_json_string(v->items[0]), "4") == 0);
  CHECK(pbr_json_object_set(v, "new", pbr_json_new_object()) && strcmp(v->keys[v->count - 1], "new") == 0);
  CHECK(pbr_json_array_append(pbr_json_get_mut(v, "extra"), pbr_json_new_string("z")));
  CHECK(pbr_json_get(v, "extra")->count == 6);
  CHECK(!pbr_json_object_set(pbr_json_get_mut(v, "extra"), "k", pbr_json_new_string("x"))); /* not an object */
  pbr_json_free(v);
}

static void test_register_new(void)
{
  const char *view = path_in("view.json"), *bak = path_in("view.json.storyback-backup");
  PbrJson *v;
  const PbrJson *e, *apps;
  char *before, *after, *again;

  write_text(view, VIEW);
  before = read_text(view);
  CHECK(pbr_launcher_register(view, bak, &ENTRY) == PBR_LAUNCHER_UPDATED);
  CHECK(!exists(path_in("view.json.storyback-tmp")));

  /* Backup = original bytes. */
  after = read_text(bak);
  CHECK(strcmp(before, after) == 0);
  free(after);

  v = parse_file(view);
  CHECK(v != NULL);
  e = pbr_json_get(pbr_json_get(v, "applications"), "U_storyback");
  CHECK(e && strcmp(pbr_json_string(pbr_json_get(e, "title")), "StoryBack") == 0);
  CHECK(e && strcmp(pbr_json_string(pbr_json_get(e, "path")), ENTRY.app_path) == 0);
  CHECK(e && strcmp(pbr_json_string(pbr_json_get(pbr_json_get(e, "icon"), "path")), ENTRY.icon) == 0);
  CHECK(e && strcmp(pbr_json_string(pbr_json_get(pbr_json_get(e, "focused_icon"), "path")),
                    ENTRY.focused_icon) == 0);
  apps = pbr_json_get(pbr_json_at(pbr_json_get(pbr_json_get(v, "view"), "groups"), 0), "apps");
  CHECK(apps && apps->count == 3 && strcmp(pbr_json_string(pbr_json_at(apps, 2)), "U_storyback") == 0);
  /* Everything else kept. */
  CHECK(strcmp(pbr_json_string(pbr_json_get(pbr_json_get(pbr_json_get(v, "applications"), "library"), "title")),
               "@Library") == 0);
  CHECK(pbr_json_get(pbr_json_get(v, "view"), "groups")->count == 2);
  pbr_json_free(v);
  after = read_text(view);
  CHECK(strstr(after, "\"weight\": 1.50") && strstr(after, "\"scale\": 1e2"));

  /* Second run: nothing to do, file untouched. */
  CHECK(pbr_launcher_register(view, bak, &ENTRY) == PBR_LAUNCHER_UNCHANGED);
  again = read_text(view);
  CHECK(strcmp(after, again) == 0);
  free(again);

  /* A later change (new title) keeps the first backup. */
  {
    PbrLauncherEntry e2 = ENTRY;
    e2.title = "StoryBack 2";
    CHECK(pbr_launcher_register(view, bak, &e2) == PBR_LAUNCHER_UPDATED);
    again = read_text(bak);
    CHECK(strcmp(before, again) == 0);
    free(again);
    v = parse_file(view);
    apps = pbr_json_get(pbr_json_at(pbr_json_get(pbr_json_get(v, "view"), "groups"), 0), "apps");
    CHECK(apps && apps->count == 3); /* not added twice */
    pbr_json_free(v);
  }
  free(after);
  free(before);
  unlink(view);
  unlink(bak);
}

/* The firmware may already list the .app under its own id with a generic
 * title ("@..."): that entry is fixed instead of adding a second one. */
static void test_register_existing_path(void)
{
  const char *view = path_in("view.json");
  PbrJson *v;
  const PbrJson *apps, *e;
  write_text(view,
             "{\"applications\": {\"U_Storyback\": {\"path\": \"/mnt/ext1/applications/StoryBack.app\","
             " \"title\": \"@StoryBack\", \"order\": 7}},"
             " \"view\": {\"groups\": [{\"apps\": [\"U_Storyback\"]}]}}");
  CHECK(pbr_launcher_register(view, NULL, &ENTRY) == PBR_LAUNCHER_UPDATED);
  v = parse_file(view);
  apps = pbr_json_get(v, "applications");
  CHECK(apps && apps->count == 1 && pbr_json_get(apps, "U_storyback") == NULL);
  e = pbr_json_get(apps, "U_Storyback");
  CHECK(e && strcmp(pbr_json_string(pbr_json_get(e, "title")), "StoryBack") == 0);
  CHECK(e && pbr_json_get(e, "order") && pbr_json_get(e, "icon"));
  CHECK(pbr_json_get(pbr_json_at(pbr_json_get(pbr_json_get(v, "view"), "groups"), 0), "apps")->count == 1);
  pbr_json_free(v);
  unlink(view);
}

static void test_register_refuses(void)
{
  const char *view = path_in("view.json");
  char *t;
  CHECK(pbr_launcher_register(path_in("missing.json"), NULL, &ENTRY) == PBR_LAUNCHER_NO_CONFIG);
  CHECK(!exists(path_in("missing.json")));

  write_text(view, "{\"applications\": [1, 2]}");
  CHECK(pbr_launcher_register(view, NULL, &ENTRY) == PBR_LAUNCHER_UNKNOWN_FORMAT);
  t = read_text(view);
  CHECK(strcmp(t, "{\"applications\": [1, 2]}") == 0);
  free(t);

  write_text(view, "{\"applications\": {}, broken");
  CHECK(pbr_launcher_register(view, path_in("bak"), &ENTRY) == PBR_LAUNCHER_UNKNOWN_FORMAT);
  CHECK(!exists(path_in("bak")));

  write_text(view, "{\"view\": {}}");
  CHECK(pbr_launcher_register(view, NULL, &ENTRY) == PBR_LAUNCHER_UNKNOWN_FORMAT);

  /* Minimal layout without groups: entry added, nothing else needed. */
  write_text(view, "{\"applications\": {}}");
  CHECK(pbr_launcher_register(view, NULL, &ENTRY) == PBR_LAUNCHER_UPDATED);
  unlink(view);
}

static void test_write_if_changed(void)
{
  const char *p = path_in("icon.bmp");
  static const unsigned char a[] = {1, 2, 3, 0, 4}, b[] = {9, 9};
  struct stat s1, s2;
  char *t;
  CHECK(pbr_launcher_write_file_if_changed(p, a, sizeof a));
  CHECK(stat(p, &s1) == 0 && s1.st_size == (off_t)sizeof a);
  CHECK(pbr_launcher_write_file_if_changed(p, a, sizeof a)); /* same bytes: no rewrite */
  CHECK(stat(p, &s2) == 0 && s2.st_ino == s1.st_ino);
  CHECK(pbr_launcher_write_file_if_changed(p, b, sizeof b));
  t = read_text(p);
  CHECK(t[0] == 9 && t[1] == 9 && t[2] == 0);
  free(t);
  CHECK(!pbr_launcher_write_file_if_changed(path_in("no/such/dir/x.bmp"), a, sizeof a));
  unlink(p);
}

int main(int argc, char **argv)
{
  snprintf(g_dir, sizeof g_dir, "%s/launcher_fixture_XXXXXX", argc > 1 ? argv[1] : ".");
  if (!mkdtemp(g_dir)) {
    printf("cannot create fixture dir\n");
    return 2;
  }
  test_json_roundtrip();
  test_register_new();
  test_register_existing_path();
  test_register_refuses();
  test_write_if_changed();
  if (rmdir(g_dir) != 0) printf("note: fixture dir not empty: %s\n", g_dir);
  printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
