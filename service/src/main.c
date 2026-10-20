/*
 * Nuvio PS5
 * Copyright (C) 2026 theghostonline
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/*
 * nuvio-ps5: resident companion payload for Nuvio TV on a jailbroken PS5.
 *
 *  - serves the PS5 build of Nuvio TV (NuvioMedia/NuvioTVSmart) on
 *    http://127.0.0.1:17600/
 *  - installs the native Nuvio app (PPSA99176, Media) that shows it full screen
 *  - provides the plugin network service Nuvio's scrapers need
 *
 * Two builds come out of this source. nuvio-ps5.elf is the installer: send it
 * once and it puts the app on the home screen. nuvio-service.elf
 * (NUVIO_EMBED_APP=0) ships inside the app's folder, and the app starts it
 * through the jailbreak's ELF loader whenever nothing answers on the port, so
 * after the first install Nuvio opens like any other app.
 */

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>

#include "hbldr/hbldr.h"
#include "nuvio.h"

int sceUserServiceInitialize(void *);

/* Finds another process with our thread name (a previous instance). */
static pid_t find_pid(const char *name) {
  int mib[4] = {1, 14, 8, 0}; /* CTL_KERN, KERN_PROC, KERN_PROC_PROC */
  pid_t mypid = getpid();
  pid_t pid = -1;
  size_t buf_size;
  uint8_t *buf;

  if (sysctl(mib, 4, NULL, &buf_size, NULL, 0) != 0)
    return -1;
  if (!(buf = malloc(buf_size)))
    return -1;
  if (sysctl(mib, 4, buf, &buf_size, NULL, 0) != 0) {
    free(buf);
    return -1;
  }
  /* struct kinfo_proc offsets on the PS5 kernel: ki_pid at 72, ki_tdname at
   * 447 (same layout as the payload SDK and the WebKit Autoloader use). */
  for (uint8_t *ptr = buf; ptr < buf + buf_size;) {
    int size = *(int *)ptr;
    pid_t ki_pid = *(pid_t *)&ptr[72];
    const char *ki_tdname = (const char *)&ptr[447];
    if (size <= 0)
      break;
    ptr += size;
    if (!strcmp(name, ki_tdname) && ki_pid != mypid)
      pid = ki_pid;
  }
  free(buf);
  return pid;
}

static void replace_previous_instance(void) {
  pid_t pid;
  int attempts = 0;

  while ((pid = find_pid(NUVIO_THREAD_NAME)) > 0 && attempts++ < 10) {
    nuvio_log("stopping previous instance pid=%d", (int)pid);
    kill(pid, SIGKILL);
    sleep(1);
  }
}

/*
 * Payload Manager loads payloads only from under /data/pldmgr. On a console
 * that has it, keep a copy of the app's service there, so an app with no ELF
 * loader on port 9021 can still have Payload Manager start it
 * (app/src/nuvio_service.c asks for exactly this path).
 */
#define PLDMGR_DIR "/data/pldmgr"
/* Payload Manager 0.6 keeps uploads in payloads/local/<name>/ and loads from
 * there; older versions use payloads/<name>/. */
#define PLDMGR_LOCAL_DIR PLDMGR_DIR "/payloads/local"
#define PLDMGR_SERVICE_DIR_06 PLDMGR_LOCAL_DIR "/nuvio"
#define PLDMGR_SERVICE_DIR_OLD PLDMGR_DIR "/payloads/nuvio"
#define APP_SERVICE_ELF NUVIO_APP_DIR "/nuvio-service.elf"

static void share_service_with_pldmgr(void) {
  struct stat pm, src, dst;
  uint8_t *elf;
  size_t size = 0;
  const char *dir;
  char path[256];

  if (stat(PLDMGR_DIR, &pm) != 0 || stat(APP_SERVICE_ELF, &src) != 0)
    return;
  dir = stat(PLDMGR_LOCAL_DIR, &pm) == 0 ? PLDMGR_SERVICE_DIR_06 : PLDMGR_SERVICE_DIR_OLD;
  snprintf(path, sizeof path, "%s/nuvio-service.elf", dir);
  if (stat(path, &dst) == 0 && dst.st_size == src.st_size && dst.st_mtime >= src.st_mtime)
    return;
  if (!(elf = fs_readfile(APP_SERVICE_ELF, &size)))
    return;
  if (nuvio_mkdir_p(dir, 0755) == 0 && nuvio_write_file(path, elf, size, 0755) == 0)
    nuvio_log("service: copied for Payload Manager to %s", dir);
  free(elf);
}

#if NUVIO_EMBED_APP
/* The tag of an in-app update this installer is finishing (update.c), or
 * empty. A file older than an hour belongs to an update that never got here. */
static void relaunch_tag(char *tag, size_t cap) {
  struct stat st;
  size_t size = 0;
  uint8_t *raw;

  tag[0] = 0;
  if (stat(NUVIO_UPDATE_RELAUNCH, &st) != 0)
    return;
  if (time(NULL) - st.st_mtime > 3600) {
    unlink(NUVIO_UPDATE_RELAUNCH);
    return;
  }
  if ((raw = fs_readfile(NUVIO_UPDATE_RELAUNCH, &size))) {
    snprintf(tag, cap, "%.*s", (int)(size < cap - 1 ? size : cap - 1), (const char *)raw);
    free(raw);
  }
}

/* Opens Nuvio again once its update is in place. */
static void finish_in_app_update(const char *tag, int reopen) {
  int status = 0;
  unlink(NUVIO_UPDATE_RELAUNCH);
  nuvio_update_mark("done", tag);
  if (reopen) {
    sleep(2);   /* let ShadowMountPlus see the new folder */
    free(nuvio_debug_launch_app(&status));
  }
}
#endif

int main(void) {
  const char *www_dir;
  int app_rc;
  int user_prio = 256;

  syscall(SYS_thr_set_name, -1, NUVIO_THREAD_NAME);
  signal(SIGPIPE, SIG_IGN);

  replace_previous_instance();
  nuvio_mkdir_p(NUVIO_DATA_DIR, 0755);
  nuvio_log("nuvio-ps5 %s starting (pid %d)", NUVIO_PS5_VERSION, (int)getpid());

  sceUserServiceInitialize(&user_prio);
  nuvio_plugin_init();
  nuvio_stream_init_module();

  if (!(www_dir = nuvio_www_prepare())) {
    nuvio_notify("Nuvio: could not unpack the app to %s", NUVIO_WWW_DIR);
    return 1;
  }

  nuvio_clock_start();

  if (nuvio_http_start(www_dir) != 0) {
    nuvio_notify("Nuvio: port %d is busy, service not started", NUVIO_PORT);
    return 2;
  }

#if NUVIO_EMBED_APP
  char update_tag[64];
  relaunch_tag(update_tag, sizeof update_tag);
  /* The native app is what the home screen shows; ShadowMountPlus registers it.
   * 1 = deferred because an app is running; retried in the loop below. */
  app_rc = nuvio_app_install_if_needed();
  if (update_tag[0]) {
    if (app_rc > 0)
      nuvio_update_mark("restart", update_tag);   /* the page closes Nuvio now */
    else
      finish_in_app_update(update_tag, 0);        /* same app build: nothing to reopen */
  }
  if (app_rc < 0)
    nuvio_notify("Nuvio: could not install the app to %s", NUVIO_APP_DIR);
  else if (app_rc > 0 && !update_tag[0])
    nuvio_notify("Nuvio %s: close the running game or app\nto finish updating Nuvio",
                 NUVIO_PS5_VERSION);
  nuvio_tile_uninstall();

  if (!NUVIO_FULLSCREEN_SHELL) {
    /* Remove hosts created by the 1.0.0/1.0.1 full-screen attempts. */
    hbldr_remove_system_app(NUVIO_TITLE_ID);
    hbldr_remove_system_app(NUVIO_HOST_TITLE_ID);
  }

  share_service_with_pldmgr();
  if (!update_tag[0])
    nuvio_notify("Nuvio %s ready\nOpen Nuvio from the home screen", NUVIO_PS5_VERSION);
#else
  /* Started by the app itself: it is already on screen, so no notification. */
  (void)app_rc;
  nuvio_log("service: started without an installer (nuvio-service.elf)");
  share_service_with_pldmgr();
#endif

  for (int tick = 0; nuvio_keep_running; tick++) {
    sleep(1);
    if (tick % 5 == 4)
      nuvio_http_watchdog();
#if NUVIO_EMBED_APP
    /* During an in-app update Nuvio is closing to be replaced: check every
     * second, so it reopens quickly. */
    if (app_rc > 0 && (update_tag[0] || tick % 10 == 9) && (app_rc = nuvio_app_install_if_needed()) == 0) {
      share_service_with_pldmgr();
      if (update_tag[0]) {
        finish_in_app_update(update_tag, 1);
        update_tag[0] = 0;
      } else {
        nuvio_notify("Nuvio %s installed\nOpen Nuvio from the home screen", NUVIO_PS5_VERSION);
      }
    }
#endif
  }

  nuvio_log("shutting down");
  nuvio_http_stop();
  return 0;
}
