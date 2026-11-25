#include "app/pbr_launcher.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common/pbr_buf.h"
#include "common/pbr_json.h"

#define MAX_CONFIG_BYTES (4u * 1024u * 1024u)

const char *pbr_launcher_status_string(PbrLauncherStatus s)
{
  switch (s) {
    case PBR_LAUNCHER_UNCHANGED: return "already registered";
    case PBR_LAUNCHER_UPDATED: return "registered";
    case PBR_LAUNCHER_NO_CONFIG: return "no launcher config";
    case PBR_LAUNCHER_UNKNOWN_FORMAT: return "unknown launcher config format, left untouched";
    case PBR_LAUNCHER_ERROR: return "error, launcher config left untouched";
  }
  return "unknown";
}

/* ---------- files ---------- */

/* Whole file into a NUL-terminated buffer. Returns 1 ok, 0 missing, -1 error. */
static int read_file(const char *path, PbrBuf *out)
{
  char chunk[8192];
  size_t n;
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) {
    if (out->len + n > MAX_CONFIG_BYTES || !pbr_buf_append(out, chunk, n)) {
      fclose(f);
      return -1;
    }
  }
  if (ferror(f) || (!out->p && !pbr_buf_reserve(out, 0))) {
    fclose(f);
    return -1;
  }
  fclose(f);
  out->p[out->len] = 0;
  return 1;
}

/* Temp file in the same folder + fsync + rename: readers see either the old
 * or the new file, never a partial one. */
static int write_file_atomic(const char *path, const void *data, size_t len)
{
  char tmp[1100];
  FILE *f;
  int ok;
  if (snprintf(tmp, sizeof tmp, "%s.storyback-tmp", path) >= (int)sizeof tmp) return 0;
  if (!(f = fopen(tmp, "wb"))) return 0;
  ok = (len == 0 || fwrite(data, 1, len, f) == len) && fflush(f) == 0 && fsync(fileno(f)) == 0;
  ok = fclose(f) == 0 && ok;
  if (!ok || rename(tmp, path) != 0) {
    remove(tmp);
    return 0;
  }
  return 1;
}

int pbr_launcher_write_file_if_changed(const char *path, const unsigned char *data, size_t len)
{
  PbrBuf cur = {0, 0, 0};
  int same = read_file(path, &cur) == 1 && cur.len == len && memcmp(cur.p, data, len) == 0;
  pbr_buf_free(&cur);
  return same || write_file_atomic(path, data, len);
}

/* ---------- view.json ---------- */

/* Sets obj[key] to the string `value` if it differs. Returns 1 ok, 0 OOM. */
static int set_string(PbrJson *obj, const char *key, const char *value, int *changed)
{
  const char *cur = pbr_json_string(pbr_json_get(obj, key));
  if (cur && strcmp(cur, value) == 0) return 1;
  *changed = 1;
  return pbr_json_object_set(obj, key, pbr_json_new_string(value));
}

/* Sets obj[key] = {"path": value}, keeping other keys of an existing object. */
static int set_icon(PbrJson *obj, const char *key, const char *value, int *changed)
{
  PbrJson *icon = pbr_json_get_mut(obj, key);
  if (icon && icon->type == PBR_JSON_OBJECT) return set_string(icon, "path", value, changed);
  *changed = 1;
  icon = pbr_json_new_object();
  if (!icon || !pbr_json_object_set(icon, "path", pbr_json_new_string(value))) {
    pbr_json_free(icon);
    return 0;
  }
  return pbr_json_object_set(obj, key, icon);
}

static PbrJson *find_entry(PbrJson *apps, const PbrLauncherEntry *e)
{
  size_t i;
  PbrJson *byid = pbr_json_get_mut(apps, e->id);
  if (byid) return byid;
  for (i = 0; i < apps->count; i++) {
    const char *path = pbr_json_string(pbr_json_get(apps->items[i], "path"));
    if (path && strcmp(path, e->app_path) == 0) return apps->items[i];
  }
  return NULL;
}

/* Appends the id to view.groups[0].apps when that list exists. */
static int add_to_first_group(PbrJson *root, const char *id)
{
  PbrJson *groups = pbr_json_get_mut(pbr_json_get_mut(root, "view"), "groups");
  PbrJson *list;
  size_t i;
  if (!groups || groups->type != PBR_JSON_ARRAY || groups->count == 0) return 1;
  list = pbr_json_get_mut(groups->items[0], "apps");
  if (!list || list->type != PBR_JSON_ARRAY) return 1;
  for (i = 0; i < list->count; i++) {
    const char *s = pbr_json_string(list->items[i]);
    if (s && strcmp(s, id) == 0) return 1;
  }
  return pbr_json_array_append(list, pbr_json_new_string(id));
}

/* Applies the entry to the parsed document. Returns the status, *changed set. */
static PbrLauncherStatus apply(PbrJson *root, const PbrLauncherEntry *e, int *changed)
{
  PbrJson *apps = pbr_json_get_mut(root, "applications");
  PbrJson *entry;
  int is_new;

  if (root->type != PBR_JSON_OBJECT || !apps || apps->type != PBR_JSON_OBJECT)
    return PBR_LAUNCHER_UNKNOWN_FORMAT;
  entry = find_entry(apps, e);
  if (entry && entry->type != PBR_JSON_OBJECT) return PBR_LAUNCHER_UNKNOWN_FORMAT;
  is_new = entry == NULL;
  if (is_new) {
    *changed = 1;
    if (!(entry = pbr_json_new_object()) || !pbr_json_object_set(apps, e->id, entry))
      return PBR_LAUNCHER_ERROR;
  }
  if (!set_string(entry, "path", e->app_path, changed) || !set_string(entry, "title", e->title, changed) ||
      !set_icon(entry, "icon", e->icon, changed) ||
      !set_icon(entry, "focused_icon", e->focused_icon, changed))
    return PBR_LAUNCHER_ERROR;
  if (is_new && !add_to_first_group(root, e->id)) return PBR_LAUNCHER_ERROR;
  return PBR_LAUNCHER_UPDATED;
}

PbrLauncherStatus pbr_launcher_register(const char *view_json, const char *backup_path,
                                        const PbrLauncherEntry *e)
{
  PbrBuf raw = {0, 0, 0}, out = {0, 0, 0};
  PbrJson *root = NULL, *check = NULL;
  PbrLauncherStatus st;
  struct stat sb;
  int rc, changed = 0;

  if (!view_json || !e || !e->id || !e->app_path || !e->title || !e->icon || !e->focused_icon)
    return PBR_LAUNCHER_ERROR;
  rc = read_file(view_json, &raw);
  if (rc == 0) return PBR_LAUNCHER_NO_CONFIG;
  if (rc < 0) {
    st = PBR_LAUNCHER_ERROR;
    goto done;
  }
  if (!(root = pbr_json_parse(raw.p, raw.len, NULL, 0))) {
    st = PBR_LAUNCHER_UNKNOWN_FORMAT;
    goto done;
  }
  st = apply(root, e, &changed);
  if (st != PBR_LAUNCHER_UPDATED) goto done;
  if (!changed) {
    st = PBR_LAUNCHER_UNCHANGED;
    goto done;
  }
  /* Never hand the firmware something we cannot read back ourselves. */
  if (!pbr_json_write(&out, root) || !(check = pbr_json_parse(out.p, out.len, NULL, 0))) {
    st = PBR_LAUNCHER_ERROR;
    goto done;
  }
  if (backup_path && stat(backup_path, &sb) != 0 && !write_file_atomic(backup_path, raw.p, raw.len)) {
    st = PBR_LAUNCHER_ERROR;
    goto done;
  }
  if (!write_file_atomic(view_json, out.p, out.len)) st = PBR_LAUNCHER_ERROR;

done:
  pbr_json_free(check);
  pbr_json_free(root);
  pbr_buf_free(&out);
  pbr_buf_free(&raw);
  return st;
}
