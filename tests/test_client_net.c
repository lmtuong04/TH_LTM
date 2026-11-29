#include "test.h"
#include "client.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "auth.h"
#include "protocol.h"
#include "server.h"

static Device make_dev(DeviceType type, const char *id, const char *name,
                       const char *pass)
{
    Device d;
    memset(&d, 0, sizeof d);
    d.type = type;
    snprintf(d.id, sizeof d.id, "%s", id);
    snprintf(d.name, sizeof d.name, "%s", name);
    snprintf(d.password, sizeof d.password, "%s", pass);
    return d;
}

static int bound_port(int fd)
{
    struct sockaddr_in addr;
    socklen_t len = sizeof addr;
    CHECK(getsockname(fd, (struct sockaddr *)&addr, &len) == 0);
    return ntohs(addr.sin_port);
}

/* B6: client_scan_ex nhận DEVICE từ udp_server thật trên loopback. */
static void test_scan(void)
{
    static Device devs[2];
    DeviceList list = { devs, 2 };
    UdpServer udp;
    DiscoveredDevice found[SCAN_MAX];
    int n, port;

    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01", "Den", "1234");
    devs[1] = make_dev(DEV_FAN, "FAN-01", "Quat", "1234");

    CHECK(udp_server_start(&udp, &list, 0) == 0);
    port = bound_port(udp.fd);

    n = client_scan_ex("app-test", "127.0.0.1", port, found, SCAN_MAX, 800);
    CHECK(n == 2);
    if (n == 2) {
        /* thứ tự phản hồi UDP không đảm bảo -> tìm theo id */
        int i_light = -1, i_fan = -1;
        for (int i = 0; i < n; i++) {
            if (strcmp(found[i].id, "LIGHT-01") == 0) i_light = i;
            if (strcmp(found[i].id, "FAN-01") == 0) i_fan = i;
        }
        CHECK(i_light >= 0 && i_fan >= 0);
        CHECK(strcmp(found[i_light].type, "light") == 0);
        CHECK(strcmp(found[i_fan].type, "fan") == 0);
        CHECK(found[i_light].port == PROTO_TCP_PORT);
        CHECK(strcmp(found[i_light].ip, "127.0.0.1") == 0);
    }

    udp_server_stop(&udp);

    /* không có server -> 0 thiết bị sau window */
    n = client_scan_ex("app-test", "127.0.0.1", 1, found, SCAN_MAX, 200);
    CHECK(n == 0);

    /* tham số sai -> -1 */
    CHECK(client_scan_ex(NULL, "127.0.0.1", port, found, SCAN_MAX, 100) == -1);
    CHECK(client_scan_ex("app", "127.0.0.1", port, found, 0, 100) == -1);
}

/* B8: client_connect_device nói chuyện với tcp_server + auth thật. */
static void test_connect_device(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    AuthTable auth;
    TcpServer srv;
    char token[MODEL_TOKEN_LEN];
    int port, rc;

    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01", "Den", "1234");

    auth_table_init(&auth);
    CHECK(tcp_server_start(&srv, &list, &auth, NULL, 0) == 0);
    port = bound_port(srv.fd);

    /* đúng mật khẩu -> 200 + token 32 hex */
    memset(token, 0, sizeof token);
    rc = client_connect_device("127.0.0.1", port, "LIGHT-01",
                               "app-xyz", "1234", token, sizeof token, 2000);
    CHECK(rc == ST_OK);
    CHECK(strlen(token) == AUTH_TOKEN_LEN);

    /* sai mật khẩu -> 401 */
    rc = client_connect_device("127.0.0.1", port, "LIGHT-01",
                               "app-xyz", "9999", token, sizeof token, 2000);
    CHECK(rc == ST_AUTH_FAILED);

    /* id không tồn tại -> 404 */
    rc = client_connect_device("127.0.0.1", port, "NOPE",
                               "app-xyz", "1234", token, sizeof token, 2000);
    CHECK(rc == ST_NOT_FOUND);

    /* không có server -> -1 */
    rc = client_connect_device("127.0.0.1", 1, "LIGHT-01",
                               "app-xyz", "1234", token, sizeof token, 500);
    CHECK(rc == -1);

    tcp_server_stop(&srv);
}

int main(void)
{
    RUN(test_scan);
    RUN(test_connect_device);
    return TEST_DONE();
}
