/*
 * Nuvio PS5
 * Copyright (C) 2026 theghostonline
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/*
 * Updating from inside Nuvio (Settings > PlayStation 5 > Nuvio PS5).
 *
 * The page asks for the install; this service reads the latest release from
 * GitHub, downloads its nuvio-ps5.elf, checks it against the
 * release's SHA256SUMS and starts it the way the app starts this service: the
 * jailbreak's ELF loader on port 9021, else Payload Manager. The new
 * installer stops this process and takes over the port. It cannot replace the
 * app while Nuvio runs, so the page then closes Nuvio, and the installer opens
 * it again once the new app is in place (UPDATE_RELAUNCH, see main.c).
 *
 * Progress lives in a file, because the instance that answers the page's
 * last questions is the new one.
 */
#include <arpa/inet.h>
#include <curl/curl.h>
#include <fcntl.h>
#include <jansson.h>
#include <netinet/in.h>
#include <openssl/evp.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "nuvio.h"

#define RELEASES "https://github.com/theghostonline1/Nuvio-PS5/releases"
#define RELEASE_API "https://api.github.com/repos/theghostonline1/Nuvio-PS5/releases/latest"
#define UPDATE_DIR NUVIO_DATA_DIR "/update"
#define UPDATE_ELF UPDATE_DIR "/nuvio-ps5.elf"
#define UPDATE_STATUS UPDATE_DIR "/status.json"
#define ELF_NAME "nuvio-ps5.elf"
#define ELF_LOADER_PORT 9021
#define PLDMGR_PORT 8084
/* Payload Manager 0.6 loads uploads from local/<name>/; older ones from <name>/. */
#define PLDMGR_LOCAL_DIR "/data/pldmgr/payloads/local"
#define PLDMGR_UPDATE_DIR PLDMGR_LOCAL_DIR "/nuvio"

extern const uint8_t cacert_pem[];
extern const size_t cacert_pem_size;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_running;

/* {"state":..., "tag":..., "done":n, "total":n, "error":...}; states: checking,
 * current, downloading, starting, restart, installing, done, error. */
static void set_status(const char *state, const char *tag, long long done, long long total,
                       const char *error) {
  json_t *o = json_object();
  json_object_set_new(o, "state", json_string(state));
  if (tag)
    json_object_set_new(o, "tag", json_string(tag));
  json_object_set_new(o, "done", json_integer(done));
  json_object_set_new(o, "total", json_integer(total));
  if (error)
    json_object_set_new(o, "error", json_string(error));
  json_object_set_new(o, "from", json_string(NUVIO_PS5_VERSION));
  nuvio_mkdir_p(UPDATE_DIR, 0755);
  json_dump_file(o, UPDATE_STATUS, JSON_COMPACT);
  json_decref(o);
  if (error)
    nuvio_log("update: %s (%s)", state, error);
  else if (strcmp(state, "downloading"))
    nuvio_log("update: %s %s", state, tag ? tag : "");
}

/* "v1.9.0" or "1.9.0" -> 1009000; 0 when unreadable. */
static long version_number(const char *v) {
  int a = 0, b = 0, c = 0;
  if (!v)
    return 0;
  if (*v == 'v' || *v == 'V')
    v++;
  if (sscanf(v, "%d.%d.%d", &a, &b, &c) < 1)
    return 0;
  return (long)a * 1000000 + (long)b * 1000 + c;
}

typedef struct {
  char *data;
  size_t len, cap;
  FILE *file;
  const char *tag;
  long long last_report_ms;
} sink_t;

static size_t on_body(char *ptr, size_t size, size_t n, void *user) {
  sink_t *s = user;
  size_t len = size * n;
  if (s->file)
    return fwrite(ptr, 1, len, s->file);
  if (s->len + len + 1 > s->cap) {
    size_t cap = (s->len + len + 1) * 2;
    char *grown = realloc(s->data, cap);
    if (!grown || cap > 4 * 1024 * 1024)
      return 0;
    s->data = grown;
    s->cap = cap;
  }
  memcpy(s->data + s->len, ptr, len);
  s->len += len;
  s->data[s->len] = 0;
  return len;
}

static int on_progress(void *user, curl_off_t total, curl_off_t now, curl_off_t ut, curl_off_t un) {
  sink_t *s = user;
  struct timeval tv;
  (void)ut;
  (void)un;
  gettimeofday(&tv, NULL);
  const long long ms = (long long)tv.tv_sec * 1000 + tv.tv_usec / 1000;
  if (s->file && ms - s->last_report_ms >= 500) {
    s->last_report_ms = ms;
    set_status("downloading", s->tag, (long long)now, (long long)total, NULL);
  }
  return 0;
}

/* GET url into s (memory, or s->file). 0 on a 2xx answer, else the HTTP status or -1. */
static int http_get(const char *url, sink_t *s, long timeout_s) {
  CURL *c = curl_easy_init();
  long status = 0;
  CURLcode rc;
  struct curl_blob ca = {(void *)cacert_pem, cacert_pem_size, CURL_BLOB_NOCOPY};

  if (!c)
    return -1;
  curl_easy_setopt(c, CURLOPT_URL, url);
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_CAINFO_BLOB, &ca);
  curl_easy_setopt(c, CURLOPT_USERAGENT, "nuvio-ps5/" NUVIO_PS5_VERSION);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
  curl_easy_setopt(c, CURLOPT_TIMEOUT, timeout_s);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_body);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, s);
  curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, on_progress);
  curl_easy_setopt(c, CURLOPT_XFERINFODATA, s);
  curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
  rc = curl_easy_perform(c);
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
  curl_easy_cleanup(c);
  if (rc != CURLE_OK) {
    nuvio_log("update: GET %s failed: %s", url, curl_easy_strerror(rc));
    return -1;
  }
  return status >= 200 && status < 300 ? 0 : status > 0 ? (int)status : -1;
}

static int sha256_file(const char *path, char hex[65]) {
  unsigned char buf[64 * 1024], md[32];
  unsigned int md_len = 0;
  int fd = open(path, O_RDONLY);
  EVP_MD_CTX *ctx;
  ssize_t n;

  if (fd < 0)
    return -1;
  if (!(ctx = EVP_MD_CTX_new()) || EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1) {
    close(fd);
    EVP_MD_CTX_free(ctx);
    return -1;
  }
  while ((n = read(fd, buf, sizeof buf)) > 0)
    EVP_DigestUpdate(ctx, buf, (size_t)n);
  close(fd);
  EVP_DigestFinal_ex(ctx, md, &md_len);
  EVP_MD_CTX_free(ctx);
  if (n < 0 || md_len != 32)
    return -1;
  for (int i = 0; i < 32; i++)
    snprintf(hex + i * 2, 3, "%02x", md[i]);
  return 0;
}

/* The digest SHA256SUMS lists for name (sha256sum format), into hex. */
static int digest_for(const char *sums, const char *name, char hex[65]) {
  for (const char *line = sums; line && *line;) {
    const char *end = strchr(line, '\n');
    size_t len = end ? (size_t)(end - line) : strlen(line);
    char row[512];
    snprintf(row, sizeof row, "%.*s", (int)(len < sizeof row - 1 ? len : sizeof row - 1), line);
    char digest[65] = {0}, file[256] = {0};
    if (sscanf(row, "%64s %255s", digest, file) == 2) {
      const char *base = file[0] == '*' ? file + 1 : file;
      if (!strcmp(base, name) && strlen(digest) == 64) {
        for (int i = 0; i < 64; i++)
          hex[i] = (char)((digest[i] >= 'A' && digest[i] <= 'F') ? digest[i] + 32 : digest[i]);
        hex[64] = 0;
        return 0;
      }
    }
    line = end ? end + 1 : NULL;
  }
  return -1;
}

static int connect_local(int port) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  struct timeval tv = {5, 0};
  struct sockaddr_in a;

  if (fd < 0)
    return -1;
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons((uint16_t)port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
    close(fd);
    return -1;
  }
  return fd;
}

/* The ELF loader runs what it receives once the connection closes. */
static int send_to_loader(const char *path) {
  static char chunk[64 * 1024];
  int in = open(path, O_RDONLY), fd, ok = 1;
  ssize_t r;

  if (in < 0)
    return -1;
  if ((fd = connect_local(ELF_LOADER_PORT)) < 0) {
    close(in);
    nuvio_log("update: no ELF loader on port %d", ELF_LOADER_PORT);
    return -1;
  }
  while (ok && (r = read(in, chunk, sizeof chunk)) > 0)
    for (ssize_t off = 0; off < r;) {
      ssize_t w = write(fd, chunk + off, (size_t)(r - off));
      if (w <= 0) {
        ok = 0;
        break;
      }
      off += w;
    }
  shutdown(fd, SHUT_WR);
  close(fd);
  close(in);
  return ok ? 0 : -1;
}

/* Payload Manager 0.6 loads only on a POST carrying its request marker;
 * older versions take a GET. */
int nuvio_pldmgr_load(const char *path) {
  static const char *methods[] = {"POST", "GET"};
  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    char req[512], reply[256] = {0};
    int status = 0, fd = connect_local(PLDMGR_PORT);
    if (fd < 0)
      return -1;
    int n = snprintf(req, sizeof req,
                     "%s /loadpayload:%s HTTP/1.0\r\nHost: 127.0.0.1\r\nX-PLDMGR-Request: 1\r\n"
                     "Content-Length: 0\r\n\r\n",
                     methods[i], path);
    if (write(fd, req, (size_t)n) == n && read(fd, reply, sizeof reply - 1) > 0)
      sscanf(reply, "HTTP/%*s %d", &status);
    close(fd);
    nuvio_log("update: Payload Manager %s %s -> %d", methods[i], path, status);
    if (status == 200 && !strstr(reply, "Invalid payload"))
      return 0;
    if (status != 404 && status != 405)
      return -1;
  }
  return -1;
}

static int start_installer(void) {
  struct stat st;
  if (send_to_loader(UPDATE_ELF) == 0)
    return 0;
  if (stat(PLDMGR_LOCAL_DIR, &st) == 0) {
    size_t size = 0;
    uint8_t *elf = fs_readfile(UPDATE_ELF, &size);
    int ok = elf && nuvio_mkdir_p(PLDMGR_UPDATE_DIR, 0755) == 0 &&
             nuvio_write_file(PLDMGR_UPDATE_DIR "/" ELF_NAME, elf, size, 0755) == 0;
    free(elf);
    if (ok && nuvio_pldmgr_load(PLDMGR_UPDATE_DIR "/" ELF_NAME) == 0)
      return 0;
  }
  return -1;
}

/* Test hook (lan-debug only): a release JSON URL in UPDATE_FEED replaces the
 * real one, so an update can be tried against a release served from a Mac. */
#define UPDATE_FEED NUVIO_DATA_DIR "/update-feed"

static void release_api(char *url, size_t cap) {
  struct stat st;
  size_t size = 0;
  uint8_t *raw;
  snprintf(url, cap, "%s", RELEASE_API);
  if (stat(NUVIO_LAN_DEBUG_FLAG, &st) != 0 || !(raw = fs_readfile(UPDATE_FEED, &size)))
    return;
  snprintf(url, cap, "%.*s", (int)(size < cap - 1 ? size : cap - 1), (const char *)raw);
  url[strcspn(url, "\r\n ")] = 0;
  free(raw);
  nuvio_log("update: test feed %s", url);
}

/* GitHub's API answers 60 calls an hour for one address, which a shared line can
 * use up (403 or 429). Its feed page has no such limit: the newest version it
 * names, with the files every release has. */
static json_t *release_from_feed(void) {
  static const char mark[] = "/releases/tag/";
  sink_t feed = {0};
  char best[64] = {0};
  json_t *release, *assets;

  if (http_get(RELEASES ".atom", &feed, 30) == 0 && feed.data) {
    for (const char *p = feed.data; (p = strstr(p, mark)) != NULL;) {
      char tag[64] = {0};
      p += sizeof mark - 1;
      snprintf(tag, sizeof tag, "%.*s", (int)strcspn(p, "\"'<&?# "), p);
      if (version_number(tag) > version_number(best))
        snprintf(best, sizeof best, "%s", tag);
    }
  }
  free(feed.data);
  if (!best[0])
    return NULL;
  release = json_object();
  assets = json_array();
  json_object_set_new(release, "tag_name", json_string(best));
  for (int i = 0; i < 2; i++) {
    const char *name = i ? "SHA256SUMS" : ELF_NAME;
    json_t *asset = json_object();
    json_object_set_new(asset, "name", json_string(name));
    json_object_set_new(asset, "browser_download_url",
                        json_sprintf(RELEASES "/download/%s/%s", best, name));
    json_array_append_new(assets, asset);
  }
  json_object_set_new(release, "assets", assets);
  return release;
}

static void *update_thread(void *arg) {
  sink_t meta = {0}, sums = {0}, elf = {0};
  json_t *release = NULL;
  char tag[64] = {0}, want[65] = {0}, got[65] = {0};
  const char *elf_url = NULL, *sums_url = NULL;
  (void)arg;

  char api[512];
  release_api(api, sizeof api);
  set_status("checking", NULL, 0, 0, NULL);
  const int answer = http_get(api, &meta, 30);
  if (answer == 0)
    release = json_loads(meta.data ? meta.data : "", 0, NULL);
  else if (answer == 403 || answer == 429)
    release = release_from_feed();
  if (!release) {
    set_status("error", NULL, 0, 0, "Could not reach GitHub");
    goto out;
  }
  snprintf(tag, sizeof tag, "%s", json_string_value(json_object_get(release, "tag_name")) ?: "");
  if (version_number(tag) <= version_number(NUVIO_PS5_VERSION)) {
    set_status("current", tag, 0, 0, NULL);
    goto out;
  }
  {
    size_t i;
    json_t *asset;
    json_array_foreach(json_object_get(release, "assets"), i, asset) {
      const char *name = json_string_value(json_object_get(asset, "name"));
      const char *url = json_string_value(json_object_get(asset, "browser_download_url"));
      if (name && url && !strcmp(name, ELF_NAME))
        elf_url = url;
      else if (name && url && !strcmp(name, "SHA256SUMS"))
        sums_url = url;
    }
  }
  if (!elf_url || !sums_url) {
    set_status("error", tag, 0, 0, "The release has no nuvio-ps5.elf or SHA256SUMS");
    goto out;
  }
  if (http_get(sums_url, &sums, 30) != 0 || digest_for(sums.data, ELF_NAME, want) != 0) {
    set_status("error", tag, 0, 0, "Could not read the release checksums");
    goto out;
  }

  nuvio_mkdir_p(UPDATE_DIR, 0755);
  elf.tag = tag;
  if (!(elf.file = fopen(UPDATE_ELF ".part", "wb"))) {
    set_status("error", tag, 0, 0, "Could not write to " UPDATE_DIR);
    goto out;
  }
  set_status("downloading", tag, 0, 0, NULL);
  const int fetched = http_get(elf_url, &elf, 600);
  fclose(elf.file);
  if (fetched != 0 || sha256_file(UPDATE_ELF ".part", got) != 0 || strcmp(got, want)) {
    unlink(UPDATE_ELF ".part");
    set_status("error", tag, 0, 0, fetched != 0 ? "The download failed" : "The download did not match its checksum");
    goto out;
  }
  rename(UPDATE_ELF ".part", UPDATE_ELF);
  chmod(UPDATE_ELF, 0755);
  nuvio_log("update: %s verified (sha256 %.16s...)", tag, got);

  /* Tells the new installer to open Nuvio again once it has replaced it. */
  nuvio_write_file(NUVIO_UPDATE_RELAUNCH, tag, strlen(tag), 0644);
  set_status("starting", tag, 0, 0, NULL);
  if (start_installer() != 0) {
    unlink(NUVIO_UPDATE_RELAUNCH);
    set_status("error", tag, 0, 0, "No ELF loader or Payload Manager answered");
    goto out;
  }
  /* The new installer stops this process within a second or two. */
  set_status("restart", tag, 0, 0, NULL);

out:
  json_decref(release);
  free(meta.data);
  free(sums.data);
  pthread_mutex_lock(&g_lock);
  g_running = 0;
  pthread_mutex_unlock(&g_lock);
  return NULL;
}

char *nuvio_update_status(void) {
  size_t size = 0;
  uint8_t *raw = fs_readfile(UPDATE_STATUS, &size);
  char *json = raw ? strndup((const char *)raw, size) : NULL;
  free(raw);
  return json ? json : strdup("{\"state\":\"idle\"}");
}

char *nuvio_update_install(void) {
  pthread_t thread;
  pthread_mutex_lock(&g_lock);
  if (!g_running) {
    g_running = 1;
    if (pthread_create(&thread, NULL, update_thread, NULL) == 0)
      pthread_detach(thread);
    else
      g_running = 0;
  }
  pthread_mutex_unlock(&g_lock);
  return strdup("{\"returnValue\":true}");
}

void nuvio_update_mark(const char *state, const char *tag) {
  set_status(state, tag, 0, 0, NULL);
}
