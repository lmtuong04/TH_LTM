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

/* B9: client_passwd_device nói chuyện PASSWD với server thật. */
static void test_passwd_device(void)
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

    CHECK(client_connect_device("127.0.0.1", port, "LIGHT-01",
                                "app-xyz", "1234",
                                token, sizeof token, 2000) == ST_OK);

    /* id không tồn tại -> 404 */
    rc = client_passwd_device("127.0.0.1", port, "NOPE", "app-xyz",
                              token, "1234", "5678", 2000);
    CHECK(rc == ST_NOT_FOUND);

    /* token rỗng -> proto_split thấy trường rỗng -> 400 */
    rc = client_passwd_device("127.0.0.1", port, "LIGHT-01", "app-xyz",
                              "", "1234", "5678", 2000);
    CHECK(rc == ST_BAD_REQUEST);

    /* mật khẩu cũ sai -> 401 */
    rc = client_passwd_device("127.0.0.1", port, "LIGHT-01", "app-xyz",
                              token, "9999", "5678", 2000);
    CHECK(rc == ST_AUTH_FAILED);

    /* đổi đúng -> 200; token cũ bị thu hồi -> PASSWD lại -> 403 */
    rc = client_passwd_device("127.0.0.1", port, "LIGHT-01", "app-xyz",
                              token, "1234", "5678", 2000);
    CHECK(rc == ST_OK);
    rc = client_passwd_device("127.0.0.1", port, "LIGHT-01", "app-xyz",
                              token, "5678", "9999", 2000);
    CHECK(rc == ST_FORBIDDEN);

    /* mật khẩu mới đã có hiệu lực: cũ -> 401, mới -> 200 */
    rc = client_connect_device("127.0.0.1", port, "LIGHT-01",
                               "app-xyz", "1234",
                               token, sizeof token, 2000);
    CHECK(rc == ST_AUTH_FAILED);
    rc = client_connect_device("127.0.0.1", port, "LIGHT-01",
                               "app-xyz", "5678",
                               token, sizeof token, 2000);
    CHECK(rc == ST_OK);

    /* không có server -> -1 */
    rc = client_passwd_device("127.0.0.1", 1, "LIGHT-01", "app-xyz",
                              token, "5678", "9999", 500);
    CHECK(rc == -1);

    tcp_server_stop(&srv);
}

/* B10: server nghe nhưng không trả lời -> recv timeout -> -1, không crash. */
static void test_recv_timeout(void)
{
    int ls, rc;
    struct sockaddr_in addr;
    socklen_t alen = sizeof addr;
    char token[MODEL_TOKEN_LEN];

    ls = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(ls >= 0);
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    CHECK(bind(ls, (struct sockaddr *)&addr, sizeof addr) == 0);
    CHECK(listen(ls, 1) == 0);
    CHECK(getsockname(ls, (struct sockaddr *)&addr, &alen) == 0);

    /* handshake xong (backlog), server không accept/trả lời -> timeout */
    rc = client_connect_device("127.0.0.1", ntohs(addr.sin_port),
                               "LIGHT-01", "app", "1234",
                               token, sizeof token, 300);
    CHECK(rc == -1);
    rc = client_passwd_device("127.0.0.1", ntohs(addr.sin_port),
                              "LIGHT-01", "app", "tok",
                              "a", "b", 300);
    CHECK(rc == -1);

    close(ls);
}

int main(void)
{
    RUN(test_scan);
    RUN(test_connect_device);
    RUN(test_passwd_device);
    RUN(test_recv_timeout);
    return TEST_DONE();
}
