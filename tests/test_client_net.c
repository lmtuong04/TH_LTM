#include "test.h"
#include "client.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "auth.h"
#include "hw.h"
#include "protocol.h"
#include "server.h"

struct udp_fixture {
    int fd;
};

struct tcp_fixture {
    int fd;
    const char *reply;
    const char *expected_request;
    int request_matched;
};

static void *send_scan_fixtures(void *arg)
{
    struct udp_fixture *fixture = arg;
    struct sockaddr_storage client;
    socklen_t client_len = sizeof client;
    char request[128];
    static const char *responses[] = {
        "NOT_DEVICE BAD light 50001 name\n",
        "DEVICE BAD light invalid name\n",
        "DEVICE LIGHT-01 light 50001 Den\n",
        "DEVICE LIGHT-01 light 50001 Den\n"
    };

    if (recvfrom(fixture->fd, request, sizeof request, 0,
                 (struct sockaddr *)&client, &client_len) <= 0)
        return NULL;
    for (size_t i = 0; i < sizeof responses / sizeof responses[0]; i++)
        sendto(fixture->fd, responses[i], strlen(responses[i]), 0,
               (struct sockaddr *)&client, client_len);
    return NULL;
}

static void *send_unexpected_tcp_reply(void *arg)
{
    struct tcp_fixture *fixture = arg;
    int conn = accept(fixture->fd, NULL, NULL);
    char request[128];
    ssize_t n;

    if (conn < 0)
        return NULL;
    n = recv(conn, request, sizeof request - 1, 0);
    if (n > 0) {
        request[n] = '\0';
        request[strcspn(request, "\r\n")] = '\0';
        fixture->request_matched =
            strcmp(request, fixture->expected_request) == 0;
        send(conn, fixture->reply, strlen(fixture->reply), 0);
    }
    close(conn);
    return NULL;
}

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
    CHECK(client_scan_ex("app", NULL, port, found, SCAN_MAX, 100) == -1);
    CHECK(client_scan_ex("app", "127.0.0.1", port, NULL, SCAN_MAX, 100) == -1);
    CHECK(client_scan_ex("app", "127.0.0.1", port, found, 0, 100) == -1);
    CHECK(client_scan_ex("app", "127.0.0.1", port, found, SCAN_MAX, 0) == -1);
    CHECK(client_scan_ex("app", " ", port, found, SCAN_MAX, 100) == -1);
}

static void test_scan_filters_bad_and_duplicate_replies(void)
{
    struct udp_fixture fixture;
    struct sockaddr_in address;
    socklen_t address_len = sizeof address;
    DiscoveredDevice found[SCAN_MAX];
    pthread_t thread;
    int n;

    fixture.fd = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(fixture.fd >= 0);
    if (fixture.fd < 0)
        return;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    CHECK(bind(fixture.fd, (struct sockaddr *)&address, sizeof address) == 0);
    CHECK(getsockname(fixture.fd, (struct sockaddr *)&address,
                      &address_len) == 0);
    CHECK(pthread_create(&thread, NULL, send_scan_fixtures, &fixture) == 0);

    n = client_scan_ex("app-test", "localhost", ntohs(address.sin_port),
                       found, SCAN_MAX, 200);
    CHECK(n == 1);
    if (n == 1) {
        CHECK_STR(found[0].id, "LIGHT-01");
        CHECK_STR(found[0].ip, "127.0.0.1");
    }

    CHECK(pthread_join(thread, NULL) == 0);
    close(fixture.fd);
}

/* B8: client_connect_device nói chuyện với tcp_server + auth thật. */
static void test_connect_device(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    AuthTable auth;
    TcpServer srv;
    char token[MODEL_TOKEN_LEN];
    char tiny_token[2];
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

    rc = client_connect_device("127.0.0.1", port, "LIGHT-01",
                               "app-xyz", "1234",
                               tiny_token, sizeof tiny_token, 2000);
    CHECK(rc == -1);

    CHECK(client_connect_device(NULL, port, "LIGHT-01", "app-xyz", "1234",
                                token, sizeof token, 2000) == -1);

    /* không có server -> -1 */
    rc = client_connect_device("127.0.0.1", 1, "LIGHT-01",
                               "app-xyz", "1234", token, sizeof token, 500);
    CHECK(rc == -1);

    tcp_server_stop(&srv);
}

static void test_connect_device_rejects_malformed_reply(void)
{
    struct tcp_fixture fixture = {
        .reply = "not a status\n",
        .expected_request = "CONNECT LIGHT-01 app-test 1234"
    };
    struct sockaddr_in address;
    socklen_t address_len = sizeof address;
    char token[MODEL_TOKEN_LEN];
    pthread_t thread;

    fixture.fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(fixture.fd >= 0);
    if (fixture.fd < 0)
        return;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    CHECK(bind(fixture.fd, (struct sockaddr *)&address, sizeof address) == 0);
    CHECK(listen(fixture.fd, 1) == 0);
    CHECK(getsockname(fixture.fd, (struct sockaddr *)&address,
                      &address_len) == 0);
    CHECK(pthread_create(&thread, NULL, send_unexpected_tcp_reply,
                         &fixture) == 0);

    CHECK(client_connect_device("127.0.0.1", ntohs(address.sin_port),
                                "LIGHT-01", "app-test", "1234",
                                token, sizeof token, 1000) == -1);

    CHECK(pthread_join(thread, NULL) == 0);
    CHECK(fixture.request_matched);
    close(fixture.fd);
}

static void test_control_client_api(void)
{
    static Device devs[2];
    DeviceList list = { devs, 2 };
    AuthTable auth;
    TcpServer srv;
    FILE *hw_output = tmpfile();
    char token[MODEL_TOKEN_LEN];
    char info[128];
    char stats[128];
    char long_field[PROTO_MAX_LINE + 1];
    int port;

    CHECK(hw_output != NULL);
    if (!hw_output)
        return;
    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01", "Den", "1234");
    devs[1] = make_dev(DEV_FAN, "FAN-01", "Quat", "1234");
    devs[1].fan_speed = 1;
    auth_table_init(&auth);
    hw_init(&list);
    hw_set_output(hw_output);
    CHECK(tcp_server_start(&srv, &list, &auth, NULL, 0) == 0);
    port = bound_port(srv.fd);

    CHECK(client_connect_device("127.0.0.1", port, "LIGHT-01",
                                "app-test", "1234",
                                token, sizeof token, 1000) == ST_OK);
    CHECK(client_send_set("127.0.0.1", port, "LIGHT-01", "app-test",
                          token, "power", "on", 1000) == ST_OK);
    CHECK(devs[0].on == 1 && devs[0].power_w == DEV_LIGHT_W);
    CHECK(client_send_set("127.0.0.1", port, "FAN-01", "app-test",
                          token, "speed", "2", 1000) == ST_OK);
    CHECK(client_send_set("127.0.0.1", port, "FAN-01", "app-test",
                          token, "power", "on", 1000) == ST_OK);
    CHECK(devs[1].on == 1 && devs[1].fan_speed == 2 &&
          devs[1].power_w == DEV_FAN_W2);

    CHECK(client_get_info("127.0.0.1", port, "FAN-01", "app-test",
                          token, info, sizeof info, 1000) == ST_OK);
    CHECK_STR(info, "type=fan on=1 speed=2 power=45");
    CHECK(client_send_set("127.0.0.1", port, "FAN-01", "app-test",
                          token, "speed", "4", 1000) == ST_INVALID_VALUE);
    CHECK(client_send_set("127.0.0.1", port, "FAN-01", "app-test",
                          "invalid", "power", "off", 1000) == ST_FORBIDDEN);
    CHECK(client_send_set("127.0.0.1", port, "FAN-01", "app-test",
                          token, "bad key", "on", 1000) == -1);
    CHECK(client_send_set("127.0.0.1", 0, "FAN-01", "app-test",
                          token, "power", "off", 1000) == -1);
    memset(long_field, 'x', sizeof long_field - 1);
    long_field[sizeof long_field - 1] = '\0';
    CHECK(client_send_set("127.0.0.1", port, long_field, "app-test",
                          token, "power", "off", 1000) == -1);

    CHECK(client_get_info("127.0.0.1", port, "FAN-01", "app-test",
                          token, info, 0, 1000) == -1);
    CHECK(client_get_info("127.0.0.1", port, "FAN-01", "app-test",
                          token, info, 1, 1000) == -1);
    CHECK(errno == EMSGSIZE);
    CHECK(client_get_info("127.0.0.1", port, "FAN-01", "app-test",
                          "invalid", info, sizeof info, 1000) == ST_FORBIDDEN);
    CHECK(client_get_info("127.0.0.1", 1, "FAN-01", "app-test",
                          token, info, sizeof info, 1000) == -1);

    /* STATS đã được implement (A13): ngày không có số liệu vẫn trả 200 */
    CHECK(client_get_stats("127.0.0.1", port, "FAN-01", "app-test",
                           token, "DAY", "2026-12-06", stats, sizeof stats,
                           1000) == ST_OK);
    CHECK(client_get_stats("127.0.0.1", 0, "FAN-01", "app-test",
                           token, "DAY", "2026-12-06", stats, sizeof stats,
                           1000) == -1);
    CHECK(client_get_stats("127.0.0.1", port, "FAN-01", "app-test",
                           token, "DAY", long_field, stats, sizeof stats,
                           1000) == -1);

    /* B16: client_send_timer — ON/OFF/CANCEL + đầu vào sai */
    CHECK(client_send_timer("127.0.0.1", port, "FAN-01", "app-test",
                            token, "ON", 60, 1000) == ST_OK);
    CHECK(devs[1].timer_action == 1);
    CHECK(client_send_timer("127.0.0.1", port, "FAN-01", "app-test",
                            token, "CANCEL", 0, 1000) == ST_OK);
    CHECK(devs[1].timer_at == 0);
    CHECK(client_send_timer("127.0.0.1", port, "FAN-01", "app-test",
                            token, "BAD", 5, 1000) == -1);
    CHECK(client_send_timer("127.0.0.1", port, "FAN-01", "app-test",
                            token, "ON", 0, 1000) == -1);
    CHECK(client_send_timer(NULL, port, "FAN-01", "app-test",
                            token, "ON", 5, 1000) == -1);
    CHECK(client_send_timer("127.0.0.1", port, "FAN-01", "app-test",
                            "bad", "ON", 5, 1000) == ST_FORBIDDEN);

    tcp_server_stop(&srv);
    hw_close();
    fclose(hw_output);
}

static void test_get_stats_parses_success_response(void)
{
    struct tcp_fixture fixture = {
        .reply = "200 hours=3.50 kwh=0.140\n",
        .expected_request =
            "STATS LIGHT-01 app-test token-123 DAY 2026-12-06"
    };
    struct sockaddr_in address;
    socklen_t address_len = sizeof address;
    char stats[128];
    pthread_t thread;

    fixture.fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(fixture.fd >= 0);
    if (fixture.fd < 0)
        return;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    CHECK(bind(fixture.fd, (struct sockaddr *)&address, sizeof address) == 0);
    CHECK(listen(fixture.fd, 1) == 0);
    CHECK(getsockname(fixture.fd, (struct sockaddr *)&address,
                      &address_len) == 0);
    CHECK(pthread_create(&thread, NULL, send_unexpected_tcp_reply,
                         &fixture) == 0);

    CHECK(client_get_stats("127.0.0.1", ntohs(address.sin_port),
                           "LIGHT-01", "app-test", "token-123",
                           "DAY", "2026-12-06", stats, sizeof stats,
                           1000) == ST_OK);
    CHECK_STR(stats, "hours=3.50 kwh=0.140");

    CHECK(pthread_join(thread, NULL) == 0);
    CHECK(fixture.request_matched);
    close(fixture.fd);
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

    CHECK(client_passwd_device(NULL, port, "LIGHT-01", "app-xyz",
                               token, "1234", "5678", 2000) == -1);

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

static void *close_conn(void *arg)
{
    int ls = *(int *)arg;
    int c = accept(ls, NULL, NULL);
    if (c >= 0)
        close(c);
    return NULL;
}

/* B19: tham số sai -> -1 (không cần server); peer đóng ngay sau accept
 * -> exchange lỗi -> -1. */
static void test_client_bad_args(void)
{
    char buf[64];
    char big[4096];
    int ls, rc;
    struct sockaddr_in addr;
    socklen_t alen = sizeof addr;
    pthread_t th;

    memset(big, 'a', sizeof big - 1);
    big[sizeof big - 1] = '\0';

    CHECK(client_passwd_device("127.0.0.1", 1, "id", "app", "t",
                               NULL, "n", 100) == -1);
    CHECK(client_passwd_device("127.0.0.1", 1, "id", "app", "t",
                               "o", NULL, 100) == -1);

    CHECK(client_send_set("127.0.0.1", 0, "id", "app", "t", "k", "v",
                          100) == -1);
    CHECK(client_send_set("127.0.0.1", 1, "", "app", "t", "k", "v",
                          100) == -1);
    CHECK(client_send_set("127.0.0.1", 1, "id", "app", "t", "k v",
                          "v", 100) == -1);
    CHECK(client_send_set("127.0.0.1", 1, big, "app", "t", "k", "v",
                          100) == -1);

    CHECK(client_get_info("127.0.0.1", 1, "id", "app", "t",
                          NULL, 0, 100) == -1);
    CHECK(client_get_info("127.0.0.1", 1, "id", "app", "",
                          buf, sizeof buf, 100) == -1);
    CHECK(client_get_info("127.0.0.1", 1, big, "app", "t",
                          buf, sizeof buf, 100) == -1);

    CHECK(client_get_stats("127.0.0.1", 1, "id", "app", "t",
                           "DAY", NULL, buf, sizeof buf, 100) == -1);
    CHECK(client_get_stats("127.0.0.1", 1, "id", "app", "t",
                           "DAY ", "2026", buf, sizeof buf, 100) == -1);
    CHECK(client_get_stats("127.0.0.1", 1, big, "app", "t",
                           "DAY", "2026", buf, sizeof buf, 100) == -1);

    CHECK(client_send_timer("127.0.0.1", 1, "id", "app", "t",
                            NULL, 5, 100) == -1);
    CHECK(client_send_timer("127.0.0.1", 1, "id", "app", "t",
                            "FOO", 5, 100) == -1);
    CHECK(client_send_timer("127.0.0.1", 1, "id", "app", "t",
                            "ON", 0, 100) == -1);
    CHECK(client_send_timer("127.0.0.1", 1, "id", "app", "t",
                            "ON", 90000, 100) == -1);
    CHECK(client_send_timer("127.0.0.1", 1, big, "app", "t",
                            "ON", 5, 100) == -1);
    CHECK(client_send_timer("127.0.0.1", 1, "id", "app", "t",
                            "CANCEL", 999, 100) == -1);   /* port 1 refused */

    /* server accept rồi đóng ngay -> gửi được, recv EOF -> -1 */
    ls = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(ls >= 0);
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    CHECK(bind(ls, (struct sockaddr *)&addr, sizeof addr) == 0);
    CHECK(listen(ls, 1) == 0);
    CHECK(getsockname(ls, (struct sockaddr *)&addr, &alen) == 0);
    CHECK(pthread_create(&th, NULL, close_conn, &ls) == 0);

    rc = client_get_info("127.0.0.1", ntohs(addr.sin_port),
                         "LIGHT-01", "app", "tok",
                         buf, sizeof buf, 1000);
    CHECK(rc == -1);

    pthread_join(th, NULL);
    close(ls);
}

int main(void)
{
    RUN(test_scan);
    RUN(test_scan_filters_bad_and_duplicate_replies);
    RUN(test_connect_device);
    RUN(test_connect_device_rejects_malformed_reply);
    RUN(test_control_client_api);
    RUN(test_get_stats_parses_success_response);
    RUN(test_passwd_device);
    RUN(test_recv_timeout);
    RUN(test_client_bad_args);
    return TEST_DONE();
}
