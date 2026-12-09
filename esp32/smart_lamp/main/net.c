#include "net.h"
#include "device.h"
#include "proto.h"

#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "NET";

static void udp_task(void *arg)
{
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in a = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons(PROTO_UDP_PORT),
    };
    char buf[PROTO_MAX_LINE];

    if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) != 0) {
        ESP_LOGE(TAG, "udp bind loi");
        if (fd >= 0)
            close(fd);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "UDP %d san sang", PROTO_UDP_PORT);

    for (;;) {
        struct sockaddr_in from;
        socklen_t flen = sizeof from;
        ssize_t n = recvfrom(fd, buf, sizeof buf - 1, 0,
                             (struct sockaddr *)&from, &flen);
        if (n <= 0)
            continue;
        buf[n] = '\0';
        if (strncmp(buf, "SCAN", 4) != 0)
            continue;
        /* DEVICE <id> <type> <tcp_port> <name> */
        char reply[128];
        int rl = snprintf(reply, sizeof reply, "DEVICE %s %s %d %s",
                          DEV_ID, DEV_TYPE, PROTO_TCP_PORT, DEV_NAME);
        sendto(fd, reply, (size_t)rl, 0,
               (struct sockaddr *)&from, flen);
    }
}

/* Xu ly tuan tu tung client (ESP32 yeu, 1-2 client du). */
static void tcp_task(void *arg)
{
    int srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int one = 1;
    struct sockaddr_in a = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons(PROTO_TCP_PORT),
    };
    struct timeval tv = { .tv_sec = 10, .tv_usec = 0 };

    if (srv < 0)
        goto fail;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(srv, (struct sockaddr *)&a, sizeof a) != 0 ||
        listen(srv, 4) != 0) {
        ESP_LOGE(TAG, "tcp bind/listen loi");
        goto fail;
    }
    ESP_LOGI(TAG, "TCP %d san sang", PROTO_TCP_PORT);

    for (;;) {
        int c = accept(srv, NULL, NULL);
        if (c < 0)
            continue;
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

        LineReader lr;
        char line[PROTO_MAX_LINE];
        line_reader_init(&lr, c);
        for (;;) {
            int r = recv_line(&lr, line, sizeof line);
            if (r <= 0 || !device_handle_command(c, line))
                break;
        }
        close(c);
    }

fail:
    if (srv >= 0)
        close(srv);
    vTaskDelete(NULL);
}

void net_start(void)
{
    xTaskCreate(udp_task, "udp_scan", 3072, NULL, 5, NULL);
    xTaskCreate(tcp_task, "tcp_srv", 4096, NULL, 5, NULL);
}
