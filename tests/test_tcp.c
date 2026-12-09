#include "test.h"
#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <math.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "hw.h"
#include "protocol.h"

static Device make_dev(DeviceType type, const char *id)
{
    Device d;
    memset(&d, 0, sizeof d);
    d.type = type;
    snprintf(d.id, sizeof d.id, "%s", id);
    return d;
}

static int bound_port(int fd)
{
    struct sockaddr_in addr;
    socklen_t len = sizeof addr;
    CHECK(getsockname(fd, (struct sockaddr *)&addr, &len) == 0);
    return ntohs(addr.sin_port);
}

static int tcp_client(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr;
    struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };

    CHECK(fd >= 0);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((uint16_t)port);
    CHECK(connect(fd, (struct sockaddr *)&addr, sizeof addr) == 0);
    return fd;
}

static void send_cmd(int fd, const char *s)
{
    CHECK(send_all(fd, s, strlen(s)) == 0);
}

/* Đọc 1 dòng phản hồi; trả 0 khi peer đóng, -1 khi timeout. */
static int recv_reply(int fd, char *buf, size_t cap)
{
    LineReader r;
    line_reader_init(&r, fd);
    return recv_line(&r, buf, cap);
}

static void test_handle_command_unit(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    AuthTable auth;
    TcpClient c;
    char reply[128];
    int sv[2];

    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01");
    auth_table_init(&auth);
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    c.fd = sv[0];
    c.list = &list;
    c.auth = &auth;
    c.conf_path = NULL;
    c.token[0] = '\0';

    /* lệnh lạ -> 400 BAD_REQUEST, client vẫn tiếp tục */
    {
        char line[] = "FOO bar";
        CHECK(tcp_handle_command(&c, line) == 1);
    }
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "400 BAD_REQUEST");

    /* dòng rỗng -> 400 */
    {
        char line[] = "";
        CHECK(tcp_handle_command(&c, line) == 1);
    }
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "400 BAD_REQUEST");

    /* QUIT -> báo ngắt, không gửi phản hồi */
    {
        char line[] = "QUIT";
        CHECK(tcp_handle_command(&c, line) == 0);
    }

    close(sv[0]);
    close(sv[1]);
}

static void test_stats_command(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    AuthTable auth;
    TcpClient c;
    char token[AUTH_TOKEN_LEN + 1];
    char line[PROTO_MAX_LINE];
    char reply[128];
    int sv[2];

    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01");
    auth_table_init(&auth);
    CHECK(auth_issue(&auth, "app-x", token, sizeof token) == 0);
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    c.fd = sv[0];
    c.list = &list;
    c.auth = &auth;
    c.conf_path = NULL;
    c.token[0] = '\0';

    /* STATS đúng -> 200 hours=.. kwh=.. (máy mới bật nên ~0) */
    snprintf(line, sizeof line, "STATS LIGHT-01 app-x %s DAY 2026-01-10",
             token);
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK(strncmp(reply, "200 hours=", 10) == 0);
    CHECK(strstr(reply, "kwh=") != NULL);

    /* period sai -> 422; key sai định dạng -> 422 */
    snprintf(line, sizeof line, "STATS LIGHT-01 app-x %s WEEK 2026-01-10",
             token);
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "422 INVALID_VALUE");

    snprintf(line, sizeof line, "STATS LIGHT-01 app-x %s DAY 10/01/2026",
             token);
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "422 INVALID_VALUE");

    /* thiếu trường -> 400; token sai -> 403; device thiếu -> 404 */
    {
        char l2[] = "STATS LIGHT-01 app-x";
        CHECK(tcp_handle_command(&c, l2) == 1);
    }
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "400 BAD_REQUEST");

    snprintf(line, sizeof line, "STATS LIGHT-01 app-x %s DAY 2026-01-10",
             "0");
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "403 FORBIDDEN");

    snprintf(line, sizeof line, "STATS NOPE app-x %s DAY 2026-01-10",
             token);
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "404 NOT_FOUND");

    close(sv[0]);
    close(sv[1]);
}

/* A14: 2 luồng SET liên tục cùng 1 Device -> mutex giữ số liệu không lệch. */
typedef struct {
    Device *d;
    int     id;
} HammerArg;

static void *hammer_set(void *p)
{
    HammerArg *a = p;
    int i;

    for (i = 0; i < 300; i++) {
        pthread_mutex_lock(&a->d->lock);
        energy_meter_update(&a->d->meter, (double)a->d->power_w,
                            time(NULL));
        device_set(a->d, "power", (i + a->id) % 2 ? "on" : "off");
        pthread_mutex_unlock(&a->d->lock);
    }
    return NULL;
}

static void test_concurrent_set(void)
{
    static Device d;
    pthread_t t1, t2;
    HammerArg a1 = { &d, 0 }, a2 = { &d, 1 };

    memset(&d, 0, sizeof d);
    d.type = DEV_LIGHT;
    snprintf(d.id, sizeof d.id, "LIGHT-01");
    pthread_mutex_init(&d.lock, NULL);

    CHECK(pthread_create(&t1, NULL, hammer_set, &a1) == 0);
    CHECK(pthread_create(&t2, NULL, hammer_set, &a2) == 0);
    pthread_join(t1, NULL);
    pthread_join(t2, NULL);

    /* số liệu không âm, không NaN, ngày lịch sử hợp lệ */
    CHECK(d.meter.total_wh >= 0.0);
    CHECK(d.meter.total_sec_on >= 0.0);
    CHECK(d.meter.cur.wh >= 0.0);
    CHECK(d.meter.cur.sec_on >= 0.0);
    CHECK(!isnan(d.meter.total_wh));
    CHECK(!isnan(d.meter.cur.wh));
    CHECK(d.meter.ndays <= d.meter.cap);
    CHECK(d.on == 0 || d.on == 1);
    CHECK(d.power_w == 0 || d.power_w == DEV_LIGHT_W);

    energy_meter_free(&d.meter);
    pthread_mutex_destroy(&d.lock);
}

/* A16+A17: TIMER ON/OFF/CANCEL, sai số giây -> 422; CONNECT sai mk
 * 5 lần -> 429 LOCKED và khoá cả mật khẩu đúng. */
static void test_timer_and_lock(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    AuthTable auth;
    TcpClient c;
    char token[AUTH_TOKEN_LEN + 1];
    char line[PROTO_MAX_LINE];
    char reply[128];
    int sv[2], i;
    time_t before;

    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01");
    snprintf(devs[0].password, sizeof devs[0].password, "1234");
    auth_table_init(&auth);
    CHECK(auth_issue(&auth, "app-x", token, sizeof token) == 0);
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    c.fd = sv[0];
    c.list = &list;
    c.auth = &auth;
    c.conf_path = NULL;
    c.token[0] = '\0';

    /* TIMER ON 60 -> 200 OK + timer_at được đặt */
    before = time(NULL);
    snprintf(line, sizeof line, "TIMER LIGHT-01 app-x %s ON 60", token);
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "200 OK");
    CHECK(devs[0].timer_at >= before + 59);
    CHECK(devs[0].timer_action == 1);

    /* CANCEL -> 200 OK + xoá lịch */
    snprintf(line, sizeof line, "TIMER LIGHT-01 app-x %s CANCEL", token);
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "200 OK");
    CHECK(devs[0].timer_at == 0);

    /* OFF 0 -> 422; action lạ -> 400; token sai -> 403 */
    snprintf(line, sizeof line, "TIMER LIGHT-01 app-x %s OFF 0", token);
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "422 INVALID_VALUE");

    snprintf(line, sizeof line, "TIMER LIGHT-01 app-x %s FOO 5", token);
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "400 BAD_REQUEST");

    snprintf(line, sizeof line, "TIMER LIGHT-01 app-x bad ON 5");
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "403 FORBIDDEN");

    /* 5 lần CONNECT sai mk: 4 x 401 rồi 429; đúng mk vẫn 429 */
    for (i = 0; i < 5; i++) {
        snprintf(line, sizeof line,
                 "CONNECT LIGHT-01 app-y sai%d", i);
        CHECK(tcp_handle_command(&c, line) == 1);
        CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
        if (i < 4)
            CHECK(strncmp(reply, "401", 3) == 0);
        else
            CHECK_STR(reply, "429 LOCKED");
    }
    {
        char l2[] = "CONNECT LIGHT-01 app-x 1234";
        CHECK(tcp_handle_command(&c, l2) == 1);
    }
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "429 LOCKED");

    close(sv[0]);
    close(sv[1]);
}

/* B19: các nhánh lỗi của tcp_handle_command — sai argc, TIMER biên,
 * CONNECT app_id quá dài, PASSWD khi config_save lỗi. */
static void test_command_errors(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    AuthTable auth;
    TcpClient c;
    char token[AUTH_TOKEN_LEN + 1];
    char line[PROTO_MAX_LINE];
    char reply[256];
    int sv[2];
    int i;

    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01");
    snprintf(devs[0].password, sizeof devs[0].password, "1234");
    auth_table_init(&auth);
    CHECK(auth_issue(&auth, "app-x", token, sizeof token) == 0);
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    c.fd = sv[0];
    c.list = &list;
    c.auth = &auth;
    c.conf_path = NULL;
    c.token[0] = '\0';

    /* mọi lệnh thiếu/thừa tham số -> 400 */
    {
        static const char *bad_argc[] = {
            "INFO LIGHT-01 app-x",
            "SET LIGHT-01 app-x tok power",
            "PASSWD LIGHT-01 app-x tok 1",
            "STATS LIGHT-01 app-x tok DAY",
            "TIMER LIGHT-01 app-x tok ON",
            NULL
        };
        for (i = 0; bad_argc[i]; i++) {
            snprintf(line, sizeof line, "%s", bad_argc[i]);
            CHECK(tcp_handle_command(&c, line) == 1);
            CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
            CHECK_STR(reply, "400 BAD_REQUEST");
        }
    }

    /* TIMER argc=6 nhưng action=CANCEL (không phải ON/OFF) -> 400;
     * cần token thật vì auth_check chạy trước khi parse action */
    snprintf(line, sizeof line,
             "TIMER LIGHT-01 app-x %s CANCEL extra", token);
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "400 BAD_REQUEST");

    /* device/token sai -> 403/404 trên INFO, SET, TIMER */
    {
        char l2[PROTO_MAX_LINE];
        snprintf(l2, sizeof l2, "INFO NOPE app-x %s", token);
        CHECK(tcp_handle_command(&c, l2) == 1);
        CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
        CHECK_STR(reply, "404 NOT_FOUND");

        snprintf(l2, sizeof l2, "SET LIGHT-01 app-x bad power on");
        CHECK(tcp_handle_command(&c, l2) == 1);
        CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
        CHECK_STR(reply, "403 FORBIDDEN");

        snprintf(l2, sizeof l2, "SET LIGHT-01 app-x %s speed 2", token);
        CHECK(tcp_handle_command(&c, l2) == 1);
        CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
        CHECK_STR(reply, "422 INVALID_VALUE");

        snprintf(l2, sizeof l2,
                 "SET LIGHT-01 app-x %s bogus x", token);
        CHECK(tcp_handle_command(&c, l2) == 1);
        CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
        CHECK_STR(reply, "400 BAD_REQUEST");

        snprintf(l2, sizeof l2, "TIMER NOPE app-x %s ON 5", token);
        CHECK(tcp_handle_command(&c, l2) == 1);
        CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
        CHECK_STR(reply, "404 NOT_FOUND");

        snprintf(l2, sizeof l2, "TIMER LIGHT-01 app-x bad ON 5");
        CHECK(tcp_handle_command(&c, l2) == 1);
        CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
        CHECK_STR(reply, "403 FORBIDDEN");
    }

    /* TIMER: số giây không hợp lệ -> 422 (abc, âm, 0, quá lớn, đuôi rác) */
    {
        static const char *bad_sec[] = {
            "ON abc", "OFF -5", "ON 0", "ON 86401", "ON 10x", NULL
        };
        for (i = 0; bad_sec[i]; i++) {
            snprintf(line, sizeof line, "TIMER LIGHT-01 app-x %s %s",
                     token, bad_sec[i]);
            CHECK(tcp_handle_command(&c, line) == 1);
            CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
            CHECK_STR(reply, "422 INVALID_VALUE");
        }
    }

    /* CONNECT: app_id quá dài -> 422 (kiểm tra trước mật khẩu? sau — mk đúng) */
    {
        char long_app[AUTH_APP_ID_LEN + 8];
        memset(long_app, 'a', sizeof long_app - 1);
        long_app[sizeof long_app - 1] = '\0';
        snprintf(line, sizeof line,
                 "CONNECT LIGHT-01 %s 1234", long_app);
        CHECK(tcp_handle_command(&c, line) == 1);
        CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
        CHECK_STR(reply, "422 INVALID_VALUE");
    }

    /* PASSWD đúng nhưng conf_path không ghi được -> 500; làm cuối vì
     * đổi mật khẩu + thu hồi token app-x. */
    c.conf_path = "/no_such_dir_xyz/conf";
    snprintf(line, sizeof line,
             "PASSWD LIGHT-01 app-x %s 1234 newpw", token);
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK(strncmp(reply, "500", 3) == 0);

    close(sv[0]);
    close(sv[1]);
}

/* B19: nhánh lỗi tầng socket — cổng đã bị chiếm, datagram méo,
 * list NULL, SET type lạ, PASSWD mật khẩu mới quá dài. */
static void test_server_edges(void)
{
    static Device devs[2];
    DeviceList list = { devs, 2 };
    AuthTable auth;
    TcpClient c, c2;
    TcpServer srv;
    UdpServer usrv;
    char token[AUTH_TOKEN_LEN + 1];
    char line[PROTO_MAX_LINE];
    char reply[256];
    char buf[PROTO_MAX_LINE * 2];
    int sv[2];

    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01");
    snprintf(devs[0].password, sizeof devs[0].password, "1234");
    devs[1] = make_dev((DeviceType)99, "UNKNOWN-01");
    auth_table_init(&auth);
    CHECK(auth_issue(&auth, "app-x", token, sizeof token) == 0);
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    c.fd = sv[0];
    c.list = &list;
    c.auth = &auth;
    c.conf_path = NULL;
    c.token[0] = '\0';

    /* SET trên type lạ: device_set OK nhưng hw switch default -> 422 */
    snprintf(line, sizeof line,
             "SET UNKNOWN-01 app-x %s power on", token);
    CHECK(tcp_handle_command(&c, line) == 1);
    CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
    CHECK_STR(reply, "422 INVALID_VALUE");

    /* PASSWD: mật khẩu mới >= DEV_PASSWD_LEN -> 422 */
    {
        char longpw[DEV_PASSWD_LEN + 4];
        memset(longpw, 'x', sizeof longpw - 1);
        longpw[sizeof longpw - 1] = '\0';
        snprintf(line, sizeof line,
                 "PASSWD LIGHT-01 app-x %s 1234 %s", token, longpw);
        CHECK(tcp_handle_command(&c, line) == 1);
        CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
        CHECK_STR(reply, "422 INVALID_VALUE");
    }

    /* list NULL -> find_device trả NULL -> 404 */
    c2 = c;
    c2.fd = sv[0];
    c2.list = NULL;
    {
        char l2[] = "INFO LIGHT-01 app-x tok";
        CHECK(tcp_handle_command(&c2, l2) == 1);
        CHECK(recv_reply(sv[1], reply, sizeof reply) == 1);
        CHECK_STR(reply, "404 NOT_FOUND");
    }

    /* udp_handle_datagram: len<=0, list NULL, không phải SCAN,
     * dài quá buffer, đuôi \r\n — sendto lỗi bị bỏ qua */
    udp_handle_datagram(-1, &list, buf, 0, NULL, 0);
    udp_handle_datagram(-1, NULL, buf, 5, NULL, 0);
    udp_handle_datagram(-1, &list, (char *)"PING x", 6, NULL, 0);
    memset(buf, 'x', sizeof buf);
    memcpy(buf, "SCAN app\n", 9);
    udp_handle_datagram(-1, &list, buf, (ssize_t)sizeof buf, NULL, 0);
    udp_handle_datagram(-1, &list, (char *)"SCAN app\r\n", 10, NULL, 0);

    /* chiếm cổng trước -> udp_open/tcp_open/start bind thất bại */
    {
        int u = socket(AF_INET, SOCK_DGRAM, 0);
        int t = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in a;
        socklen_t alen = sizeof a;
        int uport, tport;

        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = 0;
        CHECK(u >= 0 && t >= 0);
        CHECK(bind(u, (struct sockaddr *)&a, sizeof a) == 0);
        CHECK(bind(t, (struct sockaddr *)&a, sizeof a) == 0);
        CHECK(listen(t, 1) == 0);
        getsockname(u, (struct sockaddr *)&a, &alen);
        uport = ntohs(a.sin_port);
        alen = sizeof a;
        getsockname(t, (struct sockaddr *)&a, &alen);
        tport = ntohs(a.sin_port);

        CHECK(udp_open(uport) == -1);
        CHECK(tcp_open(tport) == -1);
        CHECK(udp_server_start(&usrv, &list, uport) == -1);
        CHECK(tcp_server_start(&srv, &list, &auth, NULL, tport) == -1);
        close(u);
        close(t);
    }
    /* start thất bại -> fd = -1 -> stop return sớm */
    udp_server_stop(&usrv);
    tcp_server_stop(&srv);

    close(sv[0]);
    close(sv[1]);
}

static void test_two_clients(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    TcpServer srv;
    AuthTable auth;
    char reply[128];
    int c1, c2;

    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01");
    auth_table_init(&auth);
    CHECK(tcp_server_start(&srv, &list, &auth, NULL, 0) == 0);

    /* 2 client cùng lúc: c2 không bị chặn khi c1 còn mở */
    c1 = tcp_client(bound_port(srv.fd));
    c2 = tcp_client(bound_port(srv.fd));

    send_cmd(c1, "PING\n");
    send_cmd(c2, "PING\n");
    CHECK(recv_reply(c1, reply, sizeof reply) == 1);
    CHECK_STR(reply, "400 BAD_REQUEST");
    CHECK(recv_reply(c2, reply, sizeof reply) == 1);
    CHECK_STR(reply, "400 BAD_REQUEST");

    /* QUIT -> server đóng kết nối đó, client kia vẫn sống */
    send_cmd(c1, "QUIT\n");
    CHECK(recv(c1, reply, sizeof reply, 0) == 0);   /* EOF (hoặc -1 nếu timeout) */

    send_cmd(c2, "PING\n");
    CHECK(recv_reply(c2, reply, sizeof reply) == 1);
    CHECK_STR(reply, "400 BAD_REQUEST");
    send_cmd(c2, "QUIT\n");

    tcp_server_stop(&srv);
    CHECK(srv.fd == -1);
    close(c1);
    close(c2);
}

static void test_set_over_loopback(void)
{
    static Device devs[3];
    DeviceList list = { devs, 3 };
    TcpServer srv;
    AuthTable auth;
    FILE *hw_output = tmpfile();
    char reply[128];
    char token[AUTH_TOKEN_LEN + 1];
    char command[PROTO_MAX_LINE];
    int fd;

    CHECK(hw_output != NULL);
    if (!hw_output)
        return;

    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01");
    devs[1] = make_dev(DEV_FAN, "FAN-01");
    devs[2] = make_dev(DEV_AC, "AC-01");
    snprintf(devs[0].password, sizeof devs[0].password, "1234");
    snprintf(devs[1].password, sizeof devs[1].password, "1234");
    snprintf(devs[2].password, sizeof devs[2].password, "1234");
    devs[1].fan_speed = 1;
    devs[2].ac_mode = AC_COOL;
    devs[2].ac_temp = 26;

    auth_table_init(&auth);
    hw_init(&list);
    hw_set_output(hw_output);
    CHECK(tcp_server_start(&srv, &list, &auth, NULL, 0) == 0);

    fd = tcp_client(bound_port(srv.fd));
    send_cmd(fd, "CONNECT LIGHT-01 app-test 1234\n");
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK(sscanf(reply, "200 %32s", token) == 1);

    snprintf(command, sizeof command,
             "SET LIGHT-01 app-test %s power on\n", token);
    send_cmd(fd, command);
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "200 power=40");
    CHECK(devs[0].on == 1 && devs[0].power_w == DEV_LIGHT_W);

    snprintf(command, sizeof command,
             "SET LIGHT-01 app-test %s power off\n", token);
    send_cmd(fd, command);
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "200 power=0");
    CHECK(devs[0].on == 0 && devs[0].power_w == 0);

    snprintf(command, sizeof command,
             "SET FAN-01 app-test %s speed 3\n", token);
    send_cmd(fd, command);
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "200 power=0");
    CHECK(devs[1].fan_speed == 3 && devs[1].power_w == 0);

    snprintf(command, sizeof command,
             "SET FAN-01 app-test %s power on\n", token);
    send_cmd(fd, command);
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "200 power=60");
    CHECK(devs[1].on == 1 && devs[1].power_w == DEV_FAN_W3);

    snprintf(command, sizeof command,
             "SET AC-01 app-test %s mode heat\n", token);
    send_cmd(fd, command);
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "200 power=0");
    CHECK(devs[2].ac_mode == AC_HEAT);

    snprintf(command, sizeof command,
             "SET AC-01 app-test %s temp 28\n", token);
    send_cmd(fd, command);
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "200 power=0");
    CHECK(devs[2].ac_temp == 28);

    snprintf(command, sizeof command,
             "SET AC-01 app-test %s power on\n", token);
    send_cmd(fd, command);
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "200 power=1560");
    CHECK(devs[2].on == 1 && devs[2].power_w == 1560);

    snprintf(command, sizeof command,
             "SET LIGHT-01 app-test %s power\n", token);
    send_cmd(fd, command);
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "400 BAD_REQUEST");

    snprintf(command, sizeof command,
             "SET LIGHT-01 app-test %s unknown on\n", token);
    send_cmd(fd, command);
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "400 BAD_REQUEST");

    snprintf(command, sizeof command,
             "SET FAN-01 app-test %s speed 4\n", token);
    send_cmd(fd, command);
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "422 INVALID_VALUE");

    send_cmd(fd, "SET LIGHT-01 app-test invalid power on\n");
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "403 FORBIDDEN");

    snprintf(command, sizeof command,
             "SET MISSING app-test %s power on\n", token);
    send_cmd(fd, command);
    CHECK(recv_reply(fd, reply, sizeof reply) == 1);
    CHECK_STR(reply, "404 NOT_FOUND");

    send_cmd(fd, "QUIT\n");
    CHECK(recv(fd, reply, sizeof reply, 0) == 0);
    tcp_server_stop(&srv);
    hw_close();
    fclose(hw_output);
}

int main(void)
{
    RUN(test_handle_command_unit);
    RUN(test_stats_command);
    RUN(test_timer_and_lock);
    RUN(test_command_errors);
    RUN(test_server_edges);
    RUN(test_concurrent_set);
    RUN(test_two_clients);
    RUN(test_set_over_loopback);
    return TEST_DONE();
}
