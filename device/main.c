/* device_sim – chạy trên Raspberry Pi (HW=gpio) hoặc laptop (bản console).
 * UDP discovery :50000 + TCP :50001 + hẹn giờ (scheduler).
 * Cách chạy: ./device_sim [duong_dan_devices.conf]  (mặc định device/devices.conf)
 *
 * A17: SIGINT/SIGTERM -> lưu số liệu điện năng ra <conf>.energy, tắt
 * hết thiết bị (GPIO về 0) rồi thoát. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "auth.h"
#include "config.h"
#include "device.h"
#include "hw.h"
#include "persist.h"
#include "protocol.h"
#include "scheduler.h"
#include "server.h"

static volatile sig_atomic_t g_stop;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

/* Tắt toàn bộ thiết bị: chốt điện năng tới hiện tại rồi power off. */
static void shutdown_devices(DeviceList *list)
{
    size_t i;
    time_t now = time(NULL);

    for (i = 0; i < list->n; i++) {
        Device *d = &list->items[i];

        pthread_mutex_lock(&d->lock);
        d->timer_at = 0;
        d->timer_action = 0;
        energy_meter_update(&d->meter, (double)d->power_w, now);
        device_set(d, "power", "off");
        pthread_mutex_unlock(&d->lock);

        switch (d->type) {
        case DEV_LIGHT: hw_light(d); break;
        case DEV_FAN:   hw_fan(d);   break;
        case DEV_AC:    hw_ac(d);    break;
        default:        break;
        }
    }
}

int main(int argc, char **argv)
{
    const char *conf = argc > 1 ? argv[1] : "device/devices.conf";
    char energy_path[512];
    struct sigaction sa;
    size_t n = 0;
    Device *devs;
    DeviceList list;
    AuthTable auth;
    Scheduler sched;
    UdpServer udp;
    TcpServer tcp;

    devs = config_load(conf, &n);
    if (!devs || n == 0) {
        fprintf(stderr, "device_sim: khong doc duoc %s\n", conf);
        free(devs);
        return 1;
    }
    list.items = devs;
    list.n = n;
    snprintf(energy_path, sizeof energy_path, "%s.energy", conf);
    persist_load(energy_path, &list);

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    hw_init(&list);
    auth_table_init(&auth);

    if (scheduler_start(&sched, &list) != 0 ||
        udp_server_start(&udp, &list, PROTO_UDP_PORT) != 0 ||
        tcp_server_start(&tcp, &list, &auth, conf, PROTO_TCP_PORT) != 0) {
        perror("server_start");
        scheduler_stop(&sched);
        hw_close();
        free(devs);
        return 1;
    }

    printf("device_sim: UDP :%d + TCP :%d, %zu thiet bi tu %s\n",
           PROTO_UDP_PORT, PROTO_TCP_PORT, n, conf);
    printf("Nhan Ctrl+C de luu so lieu va tat thiet bi.\n");
    while (!g_stop)
        pause();

    /* dừng scheduler + server trước để không còn timer/client can thiệp */
    tcp_server_stop(&tcp);
    udp_server_stop(&udp);
    scheduler_stop(&sched);
    shutdown_devices(&list);
    persist_save(energy_path, &list);
    hw_close();
    free(devs);
    return 0;
}
