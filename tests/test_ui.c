#define _GNU_SOURCE

#include "test.h"
#include "model.h"
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* B19: chạy ui_menu với script, output vào out_text. */
static int run_ui(Model *model, const char *script,
                  char *out_text, size_t cap)
{
    char *input = malloc(strlen(script) + 1);
    FILE *in, *out;
    int rc;

    strcpy(input, script);
    in = fmemopen(input, strlen(input), "r");
    out = fmemopen(out_text, cap, "w");
    CHECK(in != NULL && out != NULL);
    rc = ui_menu(model, in, out);
    if (in)
        fclose(in);
    if (out)
        fclose(out);
    free(input);
    return rc;
}

static void add_dev(Model *m, const char *id, const char *type,
                    const char *ip, int port, const char *token)
{
    House *h = model_find_house(m, "Nha 1");
    Room *r;
    DeviceRef d;

    if (!h) {
        h = model_add_house(m, "Nha 1");
        CHECK(h != NULL);
        r = house_add_room(h, "Phong");
    } else {
        r = house_find_room(h, "Phong");
    }
    CHECK(r != NULL);
    memset(&d, 0, sizeof d);
    snprintf(d.id, sizeof d.id, "%s", id);
    snprintf(d.type, sizeof d.type, "%s", type);
    snprintf(d.ip, sizeof d.ip, "%s", ip);
    d.port = port;
    snprintf(d.token, sizeof d.token, "%s", token);
    CHECK(room_add_device(r, &d) != NULL);
}

/* B19: model rỗng — mọi menu báo "Chua co"; menu 8 quét không thấy gì. */
static void test_menu_empty_model(void)
{
    Model model;
    char output[8192] = {0};

    model_init(&model);
    strcpy(model.app_id, "apptest");
    CHECK(run_ui(&model, "9\n10\n11\n12\n13\n14\n15\n8\n0\n",
                 output, sizeof output) == 0);
    CHECK(strstr(output, "Chua co thiet bi nao.") != NULL);
    /* broadcast có thể bị mạng chặn -> -1 ("quet that bai"), 0 thiết bị,
     * hoặc bắt được thiết bị thật trên LAN -> "lua chon khong hop le" */
    CHECK(strstr(output, "Khong tim thay thiet bi nao.") != NULL ||
          strstr(output, "quet that bai") != NULL ||
          strstr(output, "lua chon khong hop le") != NULL);
    model_free(&model);
}

/* B19: EOF giữa chừng các menu con -> return sớm, không crash. */
static void test_menu_eof_midway(void)
{
    Model model;
    char output[2048];

    model_init(&model);
    strcpy(model.app_id, "apptest");
    add_dev(&model, "LIGHT-01", "light", "127.0.0.1", 1, "tok");
    add_dev(&model, "FAN-01", "fan", "127.0.0.1", 1, "tok");

    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "9\n", output, sizeof output) == 0);       /* pick */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "9\n1\n", output, sizeof output) == 0);     /* mk */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "10\n", output, sizeof output) == 0);      /* pick */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "10\n1\n", output, sizeof output) == 0);   /* mk cu */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "11\n", output, sizeof output) == 0);      /* pick */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "11\n2\n3\n", output, sizeof output) == 0);/* toc do */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "12\n", output, sizeof output) == 0);      /* pick */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "13\n", output, sizeof output) == 0);      /* pick */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "13\n1\n1\n", output, sizeof output) == 0);/* key */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "15\n", output, sizeof output) == 0);      /* pick */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "15\n1\n", output, sizeof output) == 0);   /* action */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "15\n1\n1\n", output, sizeof output) == 0);/* giay */
    model_free(&model);
}

/* B19: input sai + lỗi mạng (port 1 -> ECONNREFUSED; IP chết ->
 * timeout) trên các menu 9/10/11/12/13/14/15. */
static void test_menu_network_paths(void)
{
    Model model;
    static char output[131072];   /* ~50 vòng menu, mỗi vòng in banner */
    const char *script =
        /* menu 9: pick xấu, kết nối bị từ chối (LIGHT), timeout (DEAD) */
        "9\nx\n"
        "9\n1\npw\n"
        "9\n5\npw\n"
        /* menu 10: pick xấu, chưa có token (NOAUTH), mk cũ=mới */
        "10\nx\n"
        "10\n4\n"
        "10\n1\nold\nold\n"
        /* menu 11: pick xấu, chưa token, thoát submenu, lựa chọn lạ,
         * bật đèn (refused), tốc độ quạt xấu, đặt tốc độ (refused),
         * AC có token -> "chi ho tro" */
        "11\nx\n"
        "11\n4\n"
        "11\n1\n0\n"
        "11\n1\n9\n"
        "11\n1\n1\n"
        "11\n2\n3\nx\n"
        "11\n2\n3\n2\n"
        "11\n3\n"
        /* menu 12: pick xấu, INFO refused */
        "12\nx\n"
        "12\n1\n"
        /* menu 13: pick xấu, chưa token, thoát, MONTH, YEAR, DAY refused */
        "13\nx\n"
        "13\n4\n"
        "13\n1\n0\n"
        "13\n1\n2\n2026-01\n"
        "13\n1\n3\n2026\n"
        "13\n1\n1\n2026-01-01\n"
        /* menu 14 dashboard + menu 15: pick xấu, chưa token, action lạ,
         * số giây xấu, ON/OFF/CANCEL refused */
        "14\n"
        "15\nx\n"
        "15\n4\n"
        "15\n1\n9\n"
        "15\n1\n1\n0\n"
        "15\n1\n1\n60\n"
        "15\n1\n2\n30\n"
        "15\n1\n3\n"
        "0\n";

    model_init(&model);
    strcpy(model.app_id, "apptest");
    add_dev(&model, "LIGHT-01", "light", "127.0.0.1", 1, "tok");
    add_dev(&model, "FAN-01", "fan", "127.0.0.1", 1, "tok");
    add_dev(&model, "AC-01", "ac", "127.0.0.1", 1, "tok");
    add_dev(&model, "NOAUTH-01", "light", "127.0.0.1", 1, "");
    add_dev(&model, "DEAD-01", "light", "10.255.255.1", 50001, "tok");

    CHECK(run_ui(&model, script, output, sizeof output) == 0);
    CHECK(strstr(output, "tu choi ket noi") != NULL);
    /* 10.255.255.1: timeout (ETIMEDOUT) hoặc unreachable tuỳ mạng */
    CHECK(strstr(output, "khong phan hoi") != NULL ||
          strstr(output, "khong ket noi duoc") != NULL);
    CHECK(strstr(output, "hay ket noi thiet bi truoc") != NULL);
    CHECK(strstr(output, "mat khau moi trung mat khau cu") != NULL);
    CHECK(strstr(output, "toc do phai tu 1 den 3") != NULL);
    CHECK(strstr(output, "chi ho tro dieu khien den va quat") != NULL);
    CHECK(strstr(output, "so giay khong hop le") != NULL);
    CHECK(strstr(output, "offline") != NULL);
    CHECK(strstr(output, "chua ket noi") != NULL);
    model_free(&model);
}

/* B19: thao tác nhà/phòng — EOF giữa chừng + xoá phòng thành công. */
static void test_menu_house_room_edges(void)
{
    Model model;
    char output[8192] = {0};

    model_init(&model);
    strcpy(model.app_id, "apptest");
    CHECK(run_ui(&model, "2\n", output, sizeof output) == 0);        /* add_house EOF */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "3\n", output, sizeof output) == 0);        /* rename_house EOF */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "4\n", output, sizeof output) == 0);        /* remove_house EOF */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "5\n", output, sizeof output) == 0);        /* read_house EOF */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "6\n", output, sizeof output) == 0);
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model, "7\n", output, sizeof output) == 0);

    /* có nhà + phòng: EOF ở từng bước con + xoá phòng OK + trùng tên */
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model,
                 "2\nNha\n5\nNha\nPhong\n"
                 "5\nNha\n",                  /* add_room: EOF ten phong */
                 output, sizeof output) == 0);
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model,
                 "2\nNha\n5\nNha\nPhong\n"
                 "6\nNha\nPhong\n",           /* rename_room: EOF ten moi */
                 output, sizeof output) == 0);
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model,
                 "2\nNha\n5\nNha\nPhong\n"
                 "7\nNha\n",                  /* remove_room: EOF ten phong */
                 output, sizeof output) == 0);
    memset(output, 0, sizeof output);
    CHECK(run_ui(&model,
                 "2\nNha\n5\nNha\nPhong\n"
                 "7\nNha\nPhong\n"            /* xoá phòng thành công */
                 "6\nNha\nKhongCo\nX\n"
                 "0\n",
                 output, sizeof output) == 0);
    CHECK(strstr(output, "Da xoa phong.") != NULL);
    CHECK(model.n_houses == 1 && model.houses[0].n_rooms == 0);

    model_free(&model);
}

static void test_menu_crud(void)
{
    Model model;
    char input_text[] =
        "2\nNha 1\n"
        "5\nNha 1\nPhong khach\n"
        "3\nNha 1\nNha moi\n"
        "6\nNha moi\nPhong khach\nPhong bep\n"
        "4\nNha moi\n"
        "0\n";
    char output_text[4096] = {0};
    FILE *in = fmemopen(input_text, sizeof input_text - 1, "r");
    FILE *out = fmemopen(output_text, sizeof output_text, "w");

    model_init(&model);
    CHECK(in != NULL && out != NULL);
    if (in && out) {
        CHECK(ui_menu(&model, in, out) == 0);
        fflush(out);
        CHECK(model.n_houses == 0);
        CHECK(strstr(output_text, "Da them nha.") != NULL);
        CHECK(strstr(output_text, "Da them phong.") != NULL);
        CHECK(strstr(output_text, "Da sua nha.") != NULL);
        CHECK(strstr(output_text, "Da sua phong.") != NULL);
        CHECK(strstr(output_text, "Da xoa nha.") != NULL);
    }
    if (in)
        fclose(in);
    if (out)
        fclose(out);
    model_free(&model);
}

static void test_menu_rejects_bad_input(void)
{
    Model model;
    char input_text[] =
        "x\n"
        "2\n"
        "\n"
        "0\n";
    char output_text[2048] = {0};
    FILE *in = fmemopen(input_text, sizeof input_text - 1, "r");
    FILE *out = fmemopen(output_text, sizeof output_text, "w");

    model_init(&model);
    CHECK(ui_menu(&model, in, out) == 0);
    fflush(out);
    CHECK(model.n_houses == 0);
    CHECK(strstr(output_text, "lua chon khong hop le") != NULL);
    CHECK(strstr(output_text, "khong the them nha") != NULL);
    fclose(in);
    fclose(out);
    model_free(&model);
}

static void test_menu_errors_and_listing(void)
{
    Model model;
    char input_text[] =
        "1\n"
        "5\nKhong co\n"
        "6\nKhong co\n"
        "7\nKhong co\n"
        "2\nNha 1\n"
        "2\nNha 1\n"
        "3\nKhong co\nNha moi\n"
        "4\nKhong co\n"
        "5\nNha 1\nPhong\n"
        "5\nNha 1\nPhong\n"
        "6\nNha 1\nKhong co\nPhong moi\n"
        "7\nNha 1\nKhong co\n"
        "1\n"
        "0\n";
    char output_text[8192] = {0};
    FILE *in = fmemopen(input_text, sizeof input_text - 1, "r");
    FILE *out = fmemopen(output_text, sizeof output_text, "w");

    model_init(&model);
    CHECK(ui_menu(&model, in, out) == 0);
    fflush(out);
    CHECK(model.n_houses == 1);
    CHECK(model.houses[0].n_rooms == 1);
    CHECK(strstr(output_text, "Chua co nha.") != NULL);
    CHECK(strstr(output_text, "khong tim thay nha") != NULL);
    CHECK(strstr(output_text, "khong the them nha") != NULL);
    CHECK(strstr(output_text, "khong the sua nha") != NULL);
    CHECK(strstr(output_text, "khong tim thay phong") != NULL);
    fclose(in);
    fclose(out);
    model_free(&model);
}

static void test_menu_handles_eof_and_long_input(void)
{
    Model model;
    char long_input[] = "12345678901234567\n0\n";
    char output_text[1024] = {0};
    FILE *in = fmemopen(long_input, sizeof long_input - 1, "r");
    FILE *out = fmemopen(output_text, sizeof output_text, "w");

    model_init(&model);
    CHECK(ui_menu(&model, in, out) == 0);
    fflush(out);
    CHECK(strstr(output_text, "du lieu qua dai") != NULL);
    fclose(in);
    fclose(out);

    in = fmemopen("", 0, "r");
    out = fmemopen(output_text, sizeof output_text, "w");
    CHECK(ui_menu(&model, in, out) == 0);
    fclose(in);
    fclose(out);
    model_free(&model);
}

static void test_menu_invalid_arguments(void)
{
    Model model;

    model_init(&model);
    CHECK(ui_menu(NULL, stdin, stdout) == -1);
    CHECK(ui_menu(&model, NULL, stdout) == -1);
    CHECK(ui_menu(&model, stdin, NULL) == -1);
    model_free(&model);
}

int main(void)
{
    puts("test_ui");
    RUN(test_menu_empty_model);
    RUN(test_menu_eof_midway);
    RUN(test_menu_network_paths);
    RUN(test_menu_house_room_edges);
    RUN(test_menu_crud);
    RUN(test_menu_rejects_bad_input);
    RUN(test_menu_errors_and_listing);
    RUN(test_menu_handles_eof_and_long_input);
    RUN(test_menu_invalid_arguments);
    return TEST_DONE();
}
