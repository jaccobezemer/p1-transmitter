// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "log_net.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

static const char *TAG = "netlog";

#define RING_SIZE 8192             // history kept in RAM (power of two)
#define NETLOG_LINE_MAX 512               // longest single log call that is kept whole

#define NETLOG_MAGIC 0x4E4C4F47u    // "NLOG": ring content is valid

// The ring lives in RAM that is not cleared at startup, so after a crash, watchdog or esp_restart
// the lines from before the restart are still there (lost after power-on or brownout).
static __NOINIT_ATTR uint32_t s_magic;
static __NOINIT_ATTR uint32_t s_total;  // bytes ever written; position in ring = s_total % RING_SIZE
static __NOINIT_ATTR char s_ring[RING_SIZE];
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_server;
static vprintf_like_t s_orig;      // the original log output (USB console)
static char s_line[NETLOG_LINE_MAX];      // format buffer, only used while holding s_lock

static void ring_put(const char *p, size_t n)
{
    for (size_t i = 0; i < n; i++) s_ring[(s_total + i) % RING_SIZE] = p[i];
    s_total += (uint32_t)n;
}

static int net_vprintf(const char *fmt, va_list ap)
{
    va_list ap2;
    va_copy(ap2, ap);
    // Only from normal task context: never from an ISR or with the scheduler stopped.
    if (s_lock && !xPortInIsrContext() && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING &&
        xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        int n = vsnprintf(s_line, sizeof(s_line), fmt, ap2);
        if (n > 0) {
            if (n >= (int)sizeof(s_line)) n = sizeof(s_line) - 1;
            ring_put(s_line, (size_t)n);
        }
        xSemaphoreGive(s_lock);
        if (s_server) xTaskNotifyGive(s_server);
    }
    va_end(ap2);
    return s_orig ? s_orig(fmt, ap) : 0;
}

void log_net_init(void)
{
    if (s_lock) return;
    esp_reset_reason_t rr = esp_reset_reason();
    bool keep = s_magic == NETLOG_MAGIC && rr != ESP_RST_POWERON && rr != ESP_RST_BROWNOUT &&
                rr != ESP_RST_UNKNOWN;
    if (keep) {
        static const char mark[] = "\n========== HERSTART (regels hierboven: vorige run) ==========\n";
        ring_put(mark, sizeof(mark) - 1);
    } else {
        s_total = 0;
        s_magic = NETLOG_MAGIC;
    }
    s_lock = xSemaphoreCreateMutex();
    s_orig = esp_log_set_vprintf(net_vprintf);
}

// Copy up to cap bytes starting at stream position *pos; returns the count (0 = nothing new).
// If the client fell behind more than the ring holds, it skips ahead.
static size_t ring_read(uint32_t *pos, char *out, size_t cap)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_total - *pos > RING_SIZE) *pos = s_total - RING_SIZE;
    size_t n = s_total - *pos;
    if (n > cap) n = cap;
    for (size_t i = 0; i < n; i++) out[i] = s_ring[(*pos + i) % RING_SIZE];
    *pos += (uint32_t)n;
    xSemaphoreGive(s_lock);
    return n;
}

// Send everything, turning "\n" into "\r\n" (plain telnet clients on Windows need the CR).
static bool send_text(int sock, const char *buf, size_t n)
{
    char out[2 * 256];
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        if (buf[i] == '\n' && (i == 0 || buf[i - 1] != '\r')) out[o++] = '\r';
        out[o++] = buf[i];
        if (o >= sizeof(out) - 2 || i == n - 1) {
            size_t done = 0;
            while (done < o) {
                int r = send(sock, out + done, o - done, 0);
                if (r <= 0) return false;
                done += (size_t)r;
            }
            o = 0;
        }
    }
    return true;
}

static void server_task(void *arg)
{
    (void)arg;
    int lsock = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (lsock < 0) {
        ESP_LOGE(TAG, "socket mislukt");
        vTaskDelete(NULL);
    }
    int one = 1;
    setsockopt(lsock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(LOG_NET_PORT),
                            .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (bind(lsock, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(lsock, 1) != 0) {
        ESP_LOGE(TAG, "bind/listen op poort %d mislukt", LOG_NET_PORT);
        close(lsock);
        vTaskDelete(NULL);
    }
    ESP_LOGI(TAG, "Logserver luistert op TCP-poort %d", LOG_NET_PORT);

    static char buf[256];
    for (;;) {
        int sock = accept(lsock, NULL, NULL);
        if (sock < 0) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        struct timeval tv = {.tv_sec = 3, .tv_usec = 0};
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        ESP_LOGI(TAG, "Logclient verbonden");

        // start with the whole history that is still in the ring
        uint32_t pos = 0;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        pos = s_total > RING_SIZE ? s_total - RING_SIZE : 0;
        xSemaphoreGive(s_lock);
        if (pos > 0) send_text(sock, "--- (oudere regels overschreven) ---\n", 37);

        bool alive = true;
        while (alive) {
            size_t n;
            while (alive && (n = ring_read(&pos, buf, sizeof(buf))) > 0) alive = send_text(sock, buf, n);
            if (!alive) break;
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));

            // A new client replaces this one; anything the client types is ignored.
            fd_set rf;
            FD_ZERO(&rf);
            FD_SET(sock, &rf);
            FD_SET(lsock, &rf);
            struct timeval zero = {0, 0};
            if (select((sock > lsock ? sock : lsock) + 1, &rf, NULL, NULL, &zero) > 0) {
                if (FD_ISSET(sock, &rf)) {
                    char junk[32];
                    if (recv(sock, junk, sizeof(junk), MSG_DONTWAIT) <= 0) alive = false;  // closed
                }
                if (FD_ISSET(lsock, &rf)) alive = false;  // another client is waiting
            }
        }
        close(sock);
        ESP_LOGI(TAG, "Logclient weg");
    }
}

void log_net_start_server(void)
{
    if (s_server || !s_lock) return;
    xTaskCreate(server_task, "netlog", 4096, NULL, 2, &s_server);
}
