#ifndef PBR_UPDATE_H
#define PBR_UPDATE_H

#include <stddef.h>

#include "ai/pbr_ai.h"
#include "common/pbr_sha256.h"
#include "common/pbr_version.h"

/* Menu > Check for updates: compares the installed version with the latest
 * release published on GitHub and, if the user agrees, downloads and installs
 * it. No InkView, no libcurl: the HTTP transport and the downloader are
 * injected, so everything here is testable on a PC.
 *
 * Privacy: only runs when the user asks. The requests carry no book text, no
 * key and no data about the reader beyond what any HTTPS request carries (the
 * User-Agent says "StoryBack/<version>").
 *
 * Release format: one ZIP asset named "StoryBack*.zip" (normally
 * StoryBack-vX.Y.Z.app.zip, made by tools/package-release.sh) that contains
 * "StoryBack.app" (or "applications/StoryBack.app"). GitHub computes a SHA-256
 * of every asset and returns it in the API as "digest": "sha256:<hex>".
 *
 * Safety: the ZIP is downloaded to a temporary file and checked against that
 * size and digest; the app is extracted (CRC-checked by miniz) next to the
 * installed one and moved over it in one rename() only if its ELF header is
 * right (32-bit little-endian ARM, not hard-float). On any failure the
 * installed app is left untouched. */

#define PBR_UPDATE_API_URL "https://api.github.com/repos/" STORYBACK_REPO "/releases/latest"
#define PBR_UPDATE_ZIP_PREFIX "StoryBack"   /* asset name: StoryBack*.zip */
#define PBR_UPDATE_ZIP_ENTRY "StoryBack.app" /* at the top of the ZIP, or under applications/ */
#define PBR_UPDATE_MAX_ZIP_BYTES (32u * 1024u * 1024u)
#define PBR_UPDATE_MAX_APP_BYTES (32u * 1024u * 1024u)
#define PBR_UPDATE_CHECK_TIMEOUT_S 20L
#define PBR_UPDATE_TIMEOUT_S 60L /* per download; stalled transfers abort sooner (curl low-speed limit) */

typedef enum {
  PBR_UPDATE_OK = 0,
  PBR_UPDATE_ERR_NETWORK,      /* DNS, connect, reset */
  PBR_UPDATE_ERR_TLS,          /* handshake / certificate (often: wrong date on the reader) */
  PBR_UPDATE_ERR_TIMEOUT,
  PBR_UPDATE_ERR_NO_RELEASE,   /* 404: no release published (or the repository is not public) */
  PBR_UPDATE_ERR_RATE_LIMIT,   /* 403 / 429: GitHub's limit for unauthenticated requests */
  PBR_UPDATE_ERR_MOVED,        /* 301/302/307/308: the repository was renamed or moved */
  PBR_UPDATE_ERR_SERVER,       /* any other HTTP status */
  PBR_UPDATE_ERR_BAD_RESPONSE, /* unparseable JSON, missing or invalid tag */
  PBR_UPDATE_ERR_NO_ASSET,     /* the release has no StoryBack*.zip (or no digest for it) */
  PBR_UPDATE_ERR_BAD_RELEASE,  /* the ZIP is not readable or has no StoryBack.app */
  PBR_UPDATE_ERR_TOO_LARGE,
  PBR_UPDATE_ERR_CHECKSUM,     /* size or SHA-256 do not match the release */
  PBR_UPDATE_ERR_NOT_APP,      /* not a PocketBook (ARM) executable */
  PBR_UPDATE_ERR_IO            /* a temporary file or the final replace failed */
} PbrUpdateStatus;

const char *pbr_update_status_string(PbrUpdateStatus s);

typedef struct {
  PbrUpdateStatus status;
  long http_status; /* last HTTP status received, 0 if none */
  char detail[256]; /* technical detail (English) for logs and dialogs */
} PbrUpdateResult;

typedef struct {
  char version[64];        /* the tag without its leading "v", e.g. "1.2.0" */
  int newer;               /* check: newer than the running version */
  char zip_url[512];       /* the StoryBack*.zip browser_download_url (https only); "" if missing */
  unsigned long zip_size;  /* bytes; 0 if missing or above PBR_UPDATE_MAX_ZIP_BYTES */
  unsigned char digest[PBR_SHA256_SIZE]; /* GitHub's SHA-256 of the asset, when has_digest */
  int has_digest;
} PbrUpdateRelease;

/* ---------- versions ---------- */

/* Parses "1.2.3" or "v1.2.3", optionally followed by "-pre" (a pre-release,
 * older than the plain version) or "+build" (ignored). Returns 1 when valid. */
int pbr_version_parse(const char *s, long v[3], int *prerelease);
/* Sets *cmp to <0, 0 or >0 as a is older, equal or newer than b. Returns 0
 * (and leaves *cmp alone) when either is not a valid version. */
int pbr_version_compare(const char *a, const char *b, int *cmp);

/* ---------- check ---------- */

/* Reads the response of GET /releases/latest. Returns 1 when the tag is a
 * valid version; the ZIP may still be missing (empty URL). Does not set newer. */
int pbr_update_parse_release(const char *json, size_t len, PbrUpdateRelease *rel, PbrUpdateResult *r);
/* 1 when the release can be installed from the app: a StoryBack*.zip with a
 * known size and a GitHub digest. */
int pbr_update_installable(const PbrUpdateRelease *rel);

/* Asks GitHub for the latest release and compares it with running_version
 * (rel->newer). Always fills r; returns 1 when r->status == PBR_UPDATE_OK. */
int pbr_update_check(PbrHttpFn http, void *http_ctx, const char *running_version, PbrUpdateRelease *rel,
                     PbrUpdateResult *r);

/* ---------- install ---------- */

/* GitHub's asset digest: exactly "sha256:" and 64 hex digits. Returns 1 and
 * fills out on success. */
int pbr_update_parse_digest(const char *digest, unsigned char out[PBR_SHA256_SIZE]);
/* 1 when the file starts with the ELF header of a 32-bit little-endian ARM
 * executable that does not use the hard-float calling convention. */
int pbr_update_is_app(const char *path);

/* Downloads the ZIP into work_dir, checks it, extracts the app to app_path
 * ".tmp" (same folder, so the final rename is atomic), checks it and renames
 * it over app_path. Always fills r; returns 1 when the new version is
 * installed. The running process keeps its (now unlinked) binary: the new
 * version starts the next time the app is opened. */
int pbr_update_install(const PbrUpdateRelease *rel, PbrDownloadFn download, void *dl_ctx, const char *app_path,
                       const char *work_dir, PbrUpdateResult *r);

#endif
