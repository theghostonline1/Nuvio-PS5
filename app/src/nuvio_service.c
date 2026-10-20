/*
 * Nuvio PS5
 * Copyright (C) 2026 theghostonline
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "nuvio_service.h"

#include "cJSON.h"
#include "evo_boot_trace.h"
#include "nuvio_bridge.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* In the app's own folder, put there by the installer or copied by hand. */
#define SERVICE_ELF     "/app0/nuvio-service.elf"
#define SERVICE_VERSION "/app0/nuvio-service.version"
/* Payload Manager loads only from under /data/pldmgr; the service keeps a
 * copy of itself there on consoles that have it (service/src/main.c):
 * payloads/local/nuvio for Payload Manager 0.6, payloads/nuvio before. */
static const char *const SERVICE_ELF_PLDMGR[] = {
    "/data/pldmgr/payloads/local/nuvio/nuvio-service.elf",
    "/data/pldmgr/payloads/nuvio/nuvio-service.elf",
};

/* Every PS5 jailbreak brings up an ELF loader here (elfldr, etaHEN, ...). */
#define ELF_LOADER_PORT 9021
/* Payload Manager's API, tried when no loader listens on 9021. */
#define PLDMGR_PORT 8084

/* The service needs a few seconds to come up (first start unpacks the page);
 * a second send inside that window would only kill the first. */
#define RESEND_GAP_S 20

static time_t s_last_send;

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int connect_port(int port, int timeout_s)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    struct timeval tv = {timeout_s, 0};
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    struct sockaddr_in a;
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

int nuvio_service_ping(void)
{
    char *body = NULL;
    /* Any status at all is an answer (a 1.7 service has no /api/ping: 404). */
    const int status = nuvio_bridge_get("/api/ping", &body);
    free(body);
    return status > 0;
}

/* "1.8.0" -> 1008000; 0 when unreadable. */
static long version_number(const char *v)
{
    int a = 0, b = 0, c = 0;
    if (!v || sscanf(v, "%d.%d.%d", &a, &b, &c) < 1)
        return 0;
    return (long)a * 1000000 + (long)b * 1000 + c;
}

static long bundled_version(void)
{
    char buf[32] = {0};
    int fd = open(SERVICE_VERSION, O_RDONLY);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n > 0)
        buf[n] = 0;
    return version_number(buf);
}

static long running_version(void)
{
    char *body = NULL;
    long v = 0;
    if (nuvio_bridge_get("/api/status", &body) == 200 && body) {
        cJSON *root = cJSON_Parse(body);
        v = version_number(cJSON_GetStringValue(cJSON_GetObjectItem(root, "version")));
        cJSON_Delete(root);
    }
    free(body);
    return v;
}

/* Streams the ELF to the loader, which runs it once the connection closes. */
static int send_to_loader(void)
{
    int in = open(SERVICE_ELF, O_RDONLY);
    if (in < 0) {
        evo_bt("service: %s missing", SERVICE_ELF);
        return -1;
    }
    int fd = connect_port(ELF_LOADER_PORT, 5);
    if (fd < 0) {
        close(in);
        evo_bt("service: no ELF loader on port %d", ELF_LOADER_PORT);
        return -1;
    }
    static char chunk[64 * 1024];
    size_t total = 0;
    int ok = 1;
    for (;;) {
        ssize_t r = read(in, chunk, sizeof chunk);
        if (r < 0) {
            ok = 0;
            break;
        }
        if (r == 0)
            break;
        for (ssize_t off = 0; off < r;) {
            ssize_t w = write(fd, chunk + off, (size_t)(r - off));
            if (w <= 0) {
                ok = 0;
                break;
            }
            off += w;
        }
        if (!ok)
            break;
        total += (size_t)r;
    }
    shutdown(fd, SHUT_WR);
    close(fd);
    close(in);
    evo_bt("service: sent %zu bytes to the loader on %d (%s)", total, ELF_LOADER_PORT,
           ok ? "ok" : "failed");
    return ok ? 0 : -1;
}

/* Payload Manager loads a payload from a path on disk. 0.6 does so only on a
 * POST carrying its request marker; older versions take a GET. */
static int pldmgr_load(const char *path, const char *method)
{
    int fd = connect_port(PLDMGR_PORT, 5);
    if (fd < 0)
        return -1;
    char req[384];
    char reply[128] = {0};
    int n = snprintf(req, sizeof req,
                     "%s /loadpayload:%s HTTP/1.0\r\nHost: 127.0.0.1\r\nX-PLDMGR-Request: 1\r\n"
                     "Content-Length: 0\r\n\r\n",
                     method, path);
    int status = 0;
    if (write(fd, req, (size_t)n) == n && read(fd, reply, sizeof reply - 1) > 0)
        sscanf(reply, "HTTP/%*s %d", &status);
    close(fd);
    evo_bt("service: asked Payload Manager (%s) to load %s -> %d", method, path, status);
    if (status == 200 && strstr(reply, "Invalid payload"))
        status = 400;
    return status;
}

static int ask_payload_manager(void)
{
    for (size_t i = 0; i < sizeof SERVICE_ELF_PLDMGR / sizeof *SERVICE_ELF_PLDMGR; i++) {
        /* The app's sandbox cannot see /data, so each path is simply asked for. */
        const char *path = SERVICE_ELF_PLDMGR[i];
        int status = pldmgr_load(path, "POST");
        if (status == 404 || status == 405)
            status = pldmgr_load(path, "GET");
        if (status == 200)
            return 0;
        if (status <= 0)
            return -1;   /* nothing listening */
    }
    return -1;
}

static int start_service(void)
{
    if (s_last_send && time(NULL) - s_last_send < RESEND_GAP_S)
        return 0;   /* the last start is still coming up */
    s_last_send = time(NULL);
    if (send_to_loader() == 0)
        return 0;
    return ask_payload_manager();
}

int nuvio_service_ensure(int wait_ms)
{
    if (nuvio_service_ping()) {
        const long running = running_version(), bundled = bundled_version();
        if (!running || !bundled || running >= bundled)
            return 1;
        /* An older Nuvio payload (say, an autoloaded 1.7) cannot serve this
         * app's page; ours replaces it (a new instance stops the old one). */
        evo_bt("service: running %ld is older than bundled %ld, replacing it", running, bundled);
        if (start_service() != 0)
            return 1;   /* keep the old one rather than none */
        usleep(1500 * 1000);
    } else {
        evo_bt("service: not answering, starting %s", SERVICE_ELF);
        if (start_service() != 0)
            return 0;
    }
    const long long end = now_ms() + wait_ms;
    do {
        if (nuvio_service_ping() && running_version() >= bundled_version()) {
            evo_bt("service: up");
            return 1;
        }
        usleep(250 * 1000);
    } while (now_ms() < end);
    return nuvio_service_ping();
}

long long nuvio_service_page_age_ms(void)
{
    char *body = NULL;
    long long age = -2;
    if (nuvio_bridge_get("/api/page/alive", &body) == 200 && body) {
        cJSON *root = cJSON_Parse(body);
        const cJSON *a = cJSON_GetObjectItem(root, "age_ms");
        if (cJSON_IsNumber(a))
            age = (long long)a->valuedouble;
        cJSON_Delete(root);
    }
    free(body);
    return age;
}
