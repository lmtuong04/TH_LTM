#include "test.h"
#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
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
    RUN(test_two_clients);
    RUN(test_set_over_loopback);
    return TEST_DONE();
}
