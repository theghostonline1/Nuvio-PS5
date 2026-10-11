/*
 * Nuvio PS5
 * Copyright (C) 2026 theghostonline
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
/*
 * The app starts its own service. The app sandbox cannot listen on a port, so
 * Nuvio's page and the player mailbox live in a payload (nuvio-service.elf,
 * shipped in the app's folder). Whenever that service does not answer - first
 * launch after a reboot, a crash, a listener that rest mode left dead - the
 * app hands the ELF to the jailbreak's loader on 127.0.0.1:9021 itself, so
 * nobody has to send or autoload a payload.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* 1 if the service answers HTTP on its port. */
int nuvio_service_ping(void);

/* Makes sure the service is up, starting (or, if an older version is
 * running, replacing) it from the app's folder. Waits up to wait_ms for it.
 * Returns 1 when it answers, 0 when it does not. */
int nuvio_service_ensure(int wait_ms);

/* Nuvio's page checks in every few seconds (POST /api/page/alive).
 * Milliseconds since its last check-in: -1 when it never has, -2 when the
 * service cannot say (a 1.7 service has no heartbeat). */
long long nuvio_service_page_age_ms(void);

#ifdef __cplusplus
}
#endif
