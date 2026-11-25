#ifndef PBR_LAUNCHER_H
#define PBR_LAUNCHER_H

#include <stddef.h>

/* Registers the app in the firmware launcher (Applications menu) so it shows a
 * proper title and icon instead of the generic user-app entry.
 *
 * The launcher reads system/config/desktop/view.json:
 *   "applications": { "<id>": { "path": "/mnt/ext1/applications/X.app",
 *                               "title": "...",
 *                               "icon": {"path": "applications/icons/x.bmp"},
 *                               "focused_icon": {"path": "..._f.bmp"} }, ... },
 *   "view": { "groups": [ { "apps": ["<id>", ...] }, ... ] }
 * (same approach as nikljuel/better-stats). Icon paths are relative to
 * /mnt/ext1; icons are 106x128 8-bit BMP files.
 *
 * Safety: the file is only rewritten when something actually changes; every
 * value already in it is kept (key order, numbers verbatim); the output is
 * re-parsed before use; the original is backed up once; and the new file
 * replaces the old one atomically (temp file + fsync + rename). An unknown
 * layout is left untouched. No InkView: host-testable. */

typedef struct {
  const char *id;           /* key in "applications", e.g. "U_storyback" */
  const char *app_path;     /* absolute path of the .app */
  const char *title;        /* name shown in the menu */
  const char *icon;         /* icon path relative to /mnt/ext1 */
  const char *focused_icon; /* icon shown when the entry is selected */
} PbrLauncherEntry;

typedef enum {
  PBR_LAUNCHER_UNCHANGED = 0, /* already registered exactly like this */
  PBR_LAUNCHER_UPDATED,       /* view.json rewritten */
  PBR_LAUNCHER_NO_CONFIG,     /* no view.json: nothing to do */
  PBR_LAUNCHER_UNKNOWN_FORMAT,/* not the expected layout: left untouched */
  PBR_LAUNCHER_ERROR          /* I/O or memory error: left untouched */
} PbrLauncherStatus;

/* Adds or updates the entry. An entry is matched by id or, failing that, by
 * app_path (the firmware may have created one with a generic title). A new
 * entry is also appended to the first launcher group. `backup_path` receives
 * a copy of the original file the first time it is changed (NULL: no backup). */
PbrLauncherStatus pbr_launcher_register(const char *view_json, const char *backup_path,
                                        const PbrLauncherEntry *entry);

/* Writes `data` to `path` atomically unless the file already has exactly
 * these bytes. Returns 1 when the file now holds them, 0 on error. */
int pbr_launcher_write_file_if_changed(const char *path, const unsigned char *data, size_t len);

const char *pbr_launcher_status_string(PbrLauncherStatus s);

#endif
