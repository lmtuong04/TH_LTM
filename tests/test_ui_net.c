#define _GNU_SOURCE

#include "test.h"
#include "ui.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "auth.h"
#include "protocol.h"
#include "server.h"

static int bound_port(int fd)
{
    struct sockaddr_in addr;
    socklen_t len = sizeof addr;
    CHECK(getsockname(fd, (struct sockaddr *)&addr, &len) == 0);
    return ntohs(addr.sin_port);
}

static Device make_dev(void)
{
    Device d;
    memset(&d, 0, sizeof d);
    d.type = DEV_LIGHT;
    strcpy(d.id, "LIGHT-01");
    strcpy(d.name, "Den");
    strcpy(d.password, "1234");
    return d;
}

/* Chạy ui_menu với kịch bản input, trả output trong out_text. */
static int run_menu(Model *model, const char *script, char *out_text, size_t cap)
{
    char *input = malloc(strlen(script) + 1);
    FILE *in, *out;
    int rc;

    strcpy(input, script);
    in = fmemopen(input, strlen(input), "r");
    out = fmemopen(out_text, cap, "w");
    CHECK(in != NULL && out != NULL);
    rc = ui_menu(model, in, out);
    fclose(in);
    fclose(out);
    free(input);
    return rc;
}

/* B7: menu 8 quet -> chon -> them vao phong (server UDP that). */
static void test_menu_scan_add(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    UdpServer udp;
    Model model;
    House *house;
    Room *room;
    char output[8192] = {0};
    char script[256];

    devs[0] = make_dev();
    model_init(&model);
    strcpy(model.app_id, "apptest");
    house = model_add_house(&model, "Nha");
    room = house_add_room(house, "Phong");

    /* client_scan() broadcast tới cổng cố định PROTO_UDP_PORT */
    CHECK(udp_server_start(&udp, &list, PROTO_UDP_PORT) == 0);

    /* script: 8=quet, chon 1, nha Nha, phong Phong, 0=thoat */
    snprintf(script, sizeof script, "8\n1\nNha\nPhong\n0\n");
    CHECK(run_menu(&model, script, output, sizeof output) == 0);

    CHECK(strstr(output, "Da them thiet bi.") != NULL);
    CHECK(room->n_devices == 1);
    if (room->n_devices == 1) {
        CHECK_STR(room->devices[0].id, "LIGHT-01");
        CHECK(room->devices[0].ip[0] != '\0');  /* ip interface thật */
        CHECK(room->devices[0].port == PROTO_TCP_PORT);
    }

    udp_server_stop(&udp);
    model_free(&model);
}

/* B8: menu 9 ket noi -> luu token (server TCP + auth that). */
static void test_menu_connect(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    AuthTable auth;
    TcpServer srv;
    Model model;
    House *house;
    Room *room;
    char output[8192] = {0};
    char script[256];
    int port;

    devs[0] = make_dev();
    auth_table_init(&auth);
    CHECK(tcp_server_start(&srv, &list, &auth, NULL, 0) == 0);
    port = bound_port(srv.fd);

    model_init(&model);
    strcpy(model.app_id, "apptest");
    house = model_add_house(&model, "Nha");
    room = house_add_room(house, "Phong");

    /* thêm DeviceRef trỏ về server thật */
    {
        DeviceRef ref;
        memset(&ref, 0, sizeof ref);
        strcpy(ref.id, "LIGHT-01");
        strcpy(ref.type, "light");
        strcpy(ref.ip, "127.0.0.1");
        ref.port = port;
        CHECK(room_add_device(room, &ref) != NULL);
    }

    /* script: 9=ket noi, chon 1, mat khau 1234, 0=thoat */
    snprintf(script, sizeof script, "9\n1\n1234\n0\n");
    CHECK(run_menu(&model, script, output, sizeof output) == 0);

    CHECK(strstr(output, "Da ket noi.") != NULL);
    CHECK(room->n_devices == 1);
    if (room->n_devices == 1)
        CHECK(strlen(room->devices[0].token) == AUTH_TOKEN_LEN);

    /* sai mật khẩu -> báo lỗi, token không đổi */
    memset(output, 0, sizeof output);
    snprintf(script, sizeof script, "9\n1\n9999\n0\n");
    CHECK(run_menu(&model, script, output, sizeof output) == 0);
    CHECK(strstr(output, "AUTH_FAILED") != NULL);

    tcp_server_stop(&srv);
    model_free(&model);
}

/* B9: menu 10 doi mat khau -> token bi xoa, phai ket noi lai. */
static void test_menu_passwd(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    AuthTable auth;
    TcpServer srv;
    Model model;
    House *house;
    Room *room;
    char output[8192] = {0};
    char script[256];
    int port;

    devs[0] = make_dev();
    auth_table_init(&auth);
    CHECK(tcp_server_start(&srv, &list, &auth, NULL, 0) == 0);
    port = bound_port(srv.fd);

    model_init(&model);
    strcpy(model.app_id, "apptest");
    house = model_add_house(&model, "Nha");
    room = house_add_room(house, "Phong");

    {
        DeviceRef ref;
        memset(&ref, 0, sizeof ref);
        strcpy(ref.id, "LIGHT-01");
        strcpy(ref.type, "light");
        strcpy(ref.ip, "127.0.0.1");
        ref.port = port;
        CHECK(room_add_device(room, &ref) != NULL);
    }

    /* 9=ket noi (1234), 10=doi mk (1234->5678), 9=ket noi mk moi, 0=thoat */
    snprintf(script, sizeof script,
             "9\n1\n1234\n10\n1\n1234\n5678\n9\n1\n5678\n0\n");
    CHECK(run_menu(&model, script, output, sizeof output) == 0);

    CHECK(strstr(output, "Da doi mat khau") != NULL);
    CHECK(strstr(output, "Da ket noi.") != NULL);
    CHECK(strcmp(devs[0].password, "5678") == 0);
    /* sau lần connect cuối token phải có lại (32 hex) */
    CHECK(strlen(room->devices[0].token) == AUTH_TOKEN_LEN);

    /* sai mật khẩu cũ -> AUTH_FAILED, token giữ nguyên */
    memset(output, 0, sizeof output);
    snprintf(script, sizeof script, "10\n1\n0000\n1111\n0\n");
    CHECK(run_menu(&model, script, output, sizeof output) == 0);
    CHECK(strstr(output, "AUTH_FAILED") != NULL);
    CHECK(strlen(room->devices[0].token) == AUTH_TOKEN_LEN);

    tcp_server_stop(&srv);
    model_free(&model);
}

int main(void)
{
    RUN(test_menu_scan_add);
    RUN(test_menu_connect);
    RUN(test_menu_passwd);
    return TEST_DONE();
}
