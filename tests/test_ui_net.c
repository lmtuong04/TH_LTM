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
#include "client.h"
#include "hw.h"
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

static void add_device_ref(Model *model, int port, const char *token)
{
    House *house = model_add_house(model, "Nha");
    Room *room = house_add_room(house, "Phong");
    DeviceRef ref;

    memset(&ref, 0, sizeof ref);
    snprintf(ref.id, sizeof ref.id, "LIGHT-01");
    snprintf(ref.type, sizeof ref.type, "light");
    snprintf(ref.ip, sizeof ref.ip, "127.0.0.1");
    ref.port = port;
    snprintf(ref.token, sizeof ref.token, "%s", token);
    CHECK(room_add_device(room, &ref) != NULL);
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

static void test_menu_device_selection_errors(void)
{
    Model model;
    char output[4096] = {0};

    model_init(&model);
    strcpy(model.app_id, "apptest");
    CHECK(run_menu(&model, "9\n10\n12\n0\n", output, sizeof output) == 0);
    CHECK(strstr(output, "Chua co thiet bi nao.") != NULL);

    model_free(&model);
    model_init(&model);
    strcpy(model.app_id, "apptest");
    add_device_ref(&model, 1, "");
    memset(output, 0, sizeof output);
    CHECK(run_menu(&model, "9\nx\n10\nx\n10\n1\n12\nx\n12\n1\n0\n",
                   output, sizeof output) == 0);
    CHECK(strstr(output, "lua chon khong hop le") != NULL);
    CHECK(strstr(output, "hay ket noi thiet bi truoc") != NULL);
    model_free(&model);
}

static void test_menu_network_errors(void)
{
    Model model;
    char output[4096] = {0};
    const char *script =
        "9\n1\n1234\n"
        "10\n1\nold\nold\n"
        "10\n1\nold\nnew\n"
        "12\n1\n"
        "0\n";

    model_init(&model);
    strcpy(model.app_id, "apptest");
    add_device_ref(&model, 1, "saved-token");
    CHECK(run_menu(&model, script, output, sizeof output) == 0);
    CHECK(strstr(output, "mat khau moi trung mat khau cu") != NULL);
    CHECK(strstr(output, "thiet bi tu choi ket noi") != NULL ||
          strstr(output, "thiet bi khong phan hoi") != NULL ||
          strstr(output, "khong ket noi duoc") != NULL);
    model_free(&model);
}

static void test_menu_controls_light_and_fan(void)
{
    static Device devs[3];
    DeviceList list = { devs, 3 };
    AuthTable auth;
    TcpServer srv;
    Model model;
    House *house;
    Room *room;
    FILE *hw_output = tmpfile();
    char output[8192] = {0};
    char token[MODEL_TOKEN_LEN];
    int port;
    const char *script =
        "11\n1\n1\n"
        "12\n1\n"
        "11\n2\n3\n2\n"
        "11\n2\n1\n"
        "12\n2\n"
        "11\n2\n3\n4\n"
        "12\n4\n"
        "0\n";
    const char *followup_script =
        "11\n1\n2\n"
        "12\n1\n"
        "11\n2\n2\n"
        "12\n2\n"
        "11\n1\n0\n"
        "11\n2\n0\n"
        "11\n3\n0\n";

    CHECK(hw_output != NULL);
    if (!hw_output)
        return;
    devs[0] = make_dev();
    devs[1] = make_dev();
    devs[1].type = DEV_FAN;
    snprintf(devs[1].id, sizeof devs[1].id, "FAN-01");
    snprintf(devs[1].name, sizeof devs[1].name, "Quat");
    devs[1].fan_speed = 1;
    devs[2] = make_dev();
    devs[2].type = (DeviceType)99;
    snprintf(devs[2].id, sizeof devs[2].id, "UNKNOWN-01");
    auth_table_init(&auth);
    hw_init(&list);
    hw_set_output(hw_output);
    CHECK(tcp_server_start(&srv, &list, &auth, NULL, 0) == 0);
    port = bound_port(srv.fd);

    CHECK(client_connect_device("127.0.0.1", port, "LIGHT-01",
                                "apptest", "1234", token, sizeof token,
                                1000) == ST_OK);
    model_init(&model);
    strcpy(model.app_id, "apptest");
    house = model_add_house(&model, "Nha");
    room = house_add_room(house, "Phong");
    {
        DeviceRef light = {0};
        DeviceRef fan = {0};
        DeviceRef ac = {0};
        DeviceRef unknown = {0};

        snprintf(light.id, sizeof light.id, "LIGHT-01");
        snprintf(light.type, sizeof light.type, "light");
        snprintf(light.ip, sizeof light.ip, "127.0.0.1");
        light.port = port;
        snprintf(light.token, sizeof light.token, "%s", token);
        snprintf(fan.id, sizeof fan.id, "FAN-01");
        snprintf(fan.type, sizeof fan.type, "fan");
        snprintf(fan.ip, sizeof fan.ip, "127.0.0.1");
        fan.port = port;
        snprintf(fan.token, sizeof fan.token, "%s", token);
        snprintf(ac.id, sizeof ac.id, "AC-01");
        snprintf(ac.type, sizeof ac.type, "ac");
        snprintf(ac.ip, sizeof ac.ip, "127.0.0.1");
        ac.port = port;
        snprintf(ac.token, sizeof ac.token, "%s", token);
        snprintf(unknown.id, sizeof unknown.id, "UNKNOWN-01");
        snprintf(unknown.type, sizeof unknown.type, "unknown");
        snprintf(unknown.ip, sizeof unknown.ip, "127.0.0.1");
        unknown.port = port;
        snprintf(unknown.token, sizeof unknown.token, "%s", token);
        CHECK(room_add_device(room, &light) != NULL);
        CHECK(room_add_device(room, &fan) != NULL);
        CHECK(room_add_device(room, &ac) != NULL);
        CHECK(room_add_device(room, &unknown) != NULL);
    }

    CHECK(run_menu(&model, script, output, sizeof output) == 0);
    CHECK(devs[0].on == 1 && devs[0].power_w == DEV_LIGHT_W);
    CHECK(devs[1].on == 1 && devs[1].fan_speed == 2 &&
          devs[1].power_w == DEV_FAN_W2);
    CHECK(strstr(output, "Da cap nhat thiet bi.") != NULL);
    CHECK(strstr(output, "toc do phai tu 1 den 3") != NULL);
    CHECK(strstr(output, "LIGHT-01   light    BAT") != NULL);
    CHECK(strstr(output, "FAN-01     fan      BAT") != NULL);
    CHECK(strstr(output, "40\n") != NULL);
    CHECK(strstr(output, "45\n") != NULL);
    CHECK(strstr(output, "thong tin thiet bi khong hop le") != NULL);

    CHECK(run_menu(&model, followup_script, output, sizeof output) == 0);
    CHECK(devs[0].on == 0 && devs[0].power_w == 0);
    CHECK(devs[1].on == 0 && devs[1].power_w == 0);
    CHECK(strstr(output, "chi ho tro dieu khien den va quat") != NULL);
    CHECK(strstr(output, "LIGHT-01   light    TAT") != NULL);
    CHECK(strstr(output, "FAN-01     fan      TAT") != NULL);

    CHECK(run_menu(&model, "11\nx\n0\n", output, sizeof output) == 0);
    CHECK(strstr(output, "lua chon khong hop le") != NULL);

    snprintf(room->devices[1].token, sizeof room->devices[1].token, "bad");
    CHECK(run_menu(&model, "11\n2\n1\n12\n2\n0\n",
                   output, sizeof output) == 0);
    CHECK(strstr(output, "FORBIDDEN") != NULL);

    room->devices[1].token[0] = '\0';
    CHECK(run_menu(&model, "11\n2\n0\n", output, sizeof output) == 0);
    CHECK(strstr(output, "hay ket noi thiet bi truoc") != NULL);

    tcp_server_stop(&srv);
    hw_close();
    fclose(hw_output);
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

/* B14: menu 13 thong ke -> STATS -> in gio + kWh + tien uoc tinh. */
static void test_menu_stats(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    AuthTable auth;
    TcpServer srv;
    Model model;
    House *house;
    Room *room;
    char output[8192] = {0};
    char token[MODEL_TOKEN_LEN];
    int port;

    devs[0] = make_dev();
    auth_table_init(&auth);
    CHECK(tcp_server_start(&srv, &list, &auth, NULL, 0) == 0);
    port = bound_port(srv.fd);

    CHECK(client_connect_device("127.0.0.1", port, "LIGHT-01",
                                "apptest", "1234", token, sizeof token,
                                1000) == ST_OK);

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
        snprintf(ref.token, sizeof ref.token, "%s", token);
        CHECK(room_add_device(room, &ref) != NULL);
    }

    /* 13=thong ke, chon 1, ky 1=DAY, key 2026-01-01, 0=thoat */
    CHECK(run_menu(&model, "13\n1\n1\n2026-01-01\n0\n",
                   output, sizeof output) == 0);
    CHECK(strstr(output, "Thoi gian hoat dong:") != NULL);
    CHECK(strstr(output, "Dien nang uoc tinh:") != NULL);
    CHECK(strstr(output, "Tien dien") != NULL);

    /* key sai định dạng -> server 422 */
    memset(output, 0, sizeof output);
    CHECK(run_menu(&model, "13\n1\n1\n01/01/2026\n0\n",
                   output, sizeof output) == 0);
    CHECK(strstr(output, "INVALID_VALUE") != NULL);

    /* chưa kết nối -> báo lỗi */
    room->devices[0].token[0] = '\0';
    memset(output, 0, sizeof output);
    CHECK(run_menu(&model, "13\n1\n0\n", output, sizeof output) == 0);
    CHECK(strstr(output, "hay ket noi thiet bi truoc") != NULL);

    tcp_server_stop(&srv);
    model_free(&model);
}

/* B16: menu 14 tong quan ANSI + menu 15 hen gio -> TIMER that. */
static void test_menu_dashboard_timer(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    AuthTable auth;
    TcpServer srv;
    Model model;
    House *house;
    Room *room;
    char output[8192] = {0};
    char token[MODEL_TOKEN_LEN];
    int port;
    const char *script =
        "14\n"                /* dashboard */
        "15\n1\n1\n5\n"        /* hen BAT sau 5s */
        "15\n1\n3\n"          /* huy hen gio */
        "15\n1\n2\n3\n"       /* hen TAT sau 3s */
        "15\n1\n1\n0\n"       /* so giay loi */
        "15\n1\n9\n"          /* lua chon loi */
        "0\n";

    devs[0] = make_dev();
    auth_table_init(&auth);
    CHECK(tcp_server_start(&srv, &list, &auth, NULL, 0) == 0);
    port = bound_port(srv.fd);

    CHECK(client_connect_device("127.0.0.1", port, "LIGHT-01",
                                "apptest", "1234", token, sizeof token,
                                1000) == ST_OK);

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
        snprintf(ref.token, sizeof ref.token, "%s", token);
        CHECK(room_add_device(room, &ref) != NULL);
    }

    CHECK(run_menu(&model, script, output, sizeof output) == 0);

    /* dashboard in bảng ANSI + trạng thái TAT (đèn đang tắt) */
    CHECK(strstr(output, "\x1b[") != NULL);
    CHECK(strstr(output, "LIGHT-01") != NULL);
    CHECK(strstr(output, "TAT") != NULL);

    /* hẹn giờ: ON -> timer_at được đặt; CANCEL -> xoá; OFF -> đặt lại;
     * số giây 0 và lựa chọn 9 -> báo lỗi */
    CHECK(strstr(output, "Da dat hen gio.") != NULL);
    CHECK(strstr(output, "so giay khong hop le") != NULL);
    CHECK(strstr(output, "lua chon khong hop le") != NULL);

    /* timer cuối cùng là OFF 3s -> timer_action == 2 */
    CHECK(devs[0].timer_action == 2);
    CHECK(devs[0].timer_at > 0);

    /* CANCEL trực tiếp qua client để chắc timer_at về 0 */
    CHECK(client_send_timer("127.0.0.1", port, "LIGHT-01", "apptest",
                            token, "CANCEL", 0, 1000) == ST_OK);
    CHECK(devs[0].timer_at == 0);

    /* TIMER với token sai -> FORBIDDEN */
    CHECK(client_send_timer("127.0.0.1", port, "LIGHT-01", "apptest",
                            "badtoken", "ON", 5, 1000) == ST_FORBIDDEN);

    /* B19: bật đèn -> dashboard in BAT màu xanh (nhánh on). */
    CHECK(client_send_set("127.0.0.1", port, "LIGHT-01", "apptest",
                          token, "power", "on", 1000) == ST_OK);
    memset(output, 0, sizeof output);
    CHECK(run_menu(&model, "14\n0\n", output, sizeof output) == 0);
    CHECK(strstr(output, "BAT") != NULL);

    /* B19: token sai qua menu -> INFO/STATS/TIMER đều báo FORBIDDEN
     * (nhánh rc > 0 của từng menu). */
    snprintf(room->devices[0].token, sizeof room->devices[0].token,
             "badtoken");
    memset(output, 0, sizeof output);
    CHECK(run_menu(&model,
                   "12\n1\n13\n1\n1\n2026-01-01\n15\n1\n1\n5\n0\n",
                   output, sizeof output) == 0);
    CHECK(strstr(output, "FORBIDDEN") != NULL);

    tcp_server_stop(&srv);
    model_free(&model);
}

/* B19: menu 8 — pick xấu, nhà/phòng không có, trùng id, EOF. Mỗi lần
 * quét chờ hết window 2s nên gộp vào 1 script. */
static void test_menu_scan_add_errors(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    UdpServer udp;
    Model model;
    House *house;
    Room *room;
    char output[16384] = {0};
    const char *script =
        "8\nx\n"                  /* pick không phải số */
        "8\n9\n"                  /* pick vượt quá kết quả */
        "8\n1\nSaiNha\nPhong\n"   /* không tìm thấy nhà */
        "8\n1\nNha\nSaiPhong\n"   /* không tìm thấy phòng */
        "8\n1\nNha\nPhong\n"      /* thêm OK */
        "8\n1\nNha\nPhong\n"      /* trùng id -> lỗi */
        "8\n1\nNha\n";            /* EOF khi nhập phòng */

    devs[0] = make_dev();
    model_init(&model);
    strcpy(model.app_id, "apptest");
    house = model_add_house(&model, "Nha");
    room = house_add_room(house, "Phong");

    CHECK(udp_server_start(&udp, &list, PROTO_UDP_PORT) == 0);
    CHECK(run_menu(&model, script, output, sizeof output) == 0);
    CHECK(strstr(output, "Da them thiet bi.") != NULL);
    CHECK(strstr(output, "khong the them thiet bi") != NULL);
    CHECK(strstr(output, "khong tim thay nha") != NULL);
    CHECK(strstr(output, "khong tim thay phong") != NULL);
    CHECK(room->n_devices == 1);

    udp_server_stop(&udp);
    model_free(&model);
}

/* B16: dashboard với thiết bị chưa kết nối + offline. */
static void test_menu_dashboard_offline(void)
{
    Model model;
    char output[8192] = {0};

    model_init(&model);
    strcpy(model.app_id, "apptest");
    add_device_ref(&model, 1, "");              /* chưa kết nối */

    /* thêm ref thứ 2 có token nhưng port đóng -> offline */
    {
        House *h = model.houses;
        Room *r = h->rooms;
        DeviceRef ref;
        memset(&ref, 0, sizeof ref);
        strcpy(ref.id, "FAN-09");
        strcpy(ref.type, "fan");
        strcpy(ref.ip, "127.0.0.1");
        ref.port = 1;
        strcpy(ref.token, "sometoken");
        CHECK(room_add_device(r, &ref) != NULL);
    }

    /* 14 = dashboard (không cần input), 15 = hen gio model rỗng? còn
     * device nên vào submenu: chon 1, so giay 0 -> loi, roi 0 thoat */
    CHECK(run_menu(&model, "14\n15\n2\n1\n0\n0\n",
                   output, sizeof output) == 0);
    CHECK(strstr(output, "chua ket noi") != NULL);
    CHECK(strstr(output, "offline") != NULL);
    CHECK(strstr(output, "so giay khong hop le") != NULL);

    /* model rỗng: 14 và 15 đều báo chưa có thiết bị */
    model_free(&model);
    model_init(&model);
    strcpy(model.app_id, "apptest");
    memset(output, 0, sizeof output);
    CHECK(run_menu(&model, "14\n15\n0\n",
                   output, sizeof output) == 0);
    CHECK(strstr(output, "Chua co thiet bi nao.") != NULL);

    model_free(&model);
}

int main(void)
{
    RUN(test_menu_scan_add);
    RUN(test_menu_connect);
    RUN(test_menu_device_selection_errors);
    RUN(test_menu_network_errors);
    RUN(test_menu_controls_light_and_fan);
    RUN(test_menu_passwd);
    RUN(test_menu_stats);
    RUN(test_menu_dashboard_timer);
    RUN(test_menu_dashboard_offline);
    RUN(test_menu_scan_add_errors);
    return TEST_DONE();
}
