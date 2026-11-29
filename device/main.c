/* device_sim – chạy trên Raspberry Pi (HW=gpio) hoặc laptop (bản console).
 * UDP discovery :50000 + TCP :50001 (đọc lệnh từ devices.conf).
 * Cách chạy: ./device_sim [duong_dan_devices.conf]  (mặc định device/devices.conf) */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "auth.h"
#include "config.h"
#include "device.h"
#include "hw.h"
#include "protocol.h"
#include "server.h"

int main(int argc, char **argv)
{
    const char *conf = argc > 1 ? argv[1] : "device/devices.conf";
    size_t n = 0;
    Device *devs;
    DeviceList list;
    AuthTable auth;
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

    if (hw_init(&list) != 0)
        fprintf(stderr, "device_sim: hw_init loi, van chay khong GPIO\n");
    auth_table_init(&auth);

    if (udp_server_start(&udp, &list, PROTO_UDP_PORT) != 0 ||
        tcp_server_start(&tcp, &list, &auth, conf, PROTO_TCP_PORT) != 0) {
        perror("server_start");
        hw_close();
        free(devs);
        return 1;
    }

    printf("device_sim: UDP :%d + TCP :%d, %zu thiet bi tu %s\n",
           PROTO_UDP_PORT, PROTO_TCP_PORT, n, conf);
    for (;;)
        pause();

    /* khong toi day duoc */
    tcp_server_stop(&tcp);
    udp_server_stop(&udp);
    hw_close();
    free(devs);
    return 0;
}
