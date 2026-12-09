#include "ui.h"

#include "client.h"
#include "protocol.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* B14: giá điện ước tính (đồng/kWh). Đề cho phép bậc thang nhưng không
 * bắt buộc -> dùng giá phẳng, đủ để in "ước tính tiền điện". */
#define ELECTRICITY_PRICE_VND 1800.0

static int read_line(FILE *in, FILE *out, const char *prompt,
                     char *buffer, size_t size)
{
    if (fputs(prompt, out) == EOF || !fgets(buffer, size, in))
        return -1;
    if (!strchr(buffer, '\n') && !feof(in)) {
        int c;
        while ((c = fgetc(in)) != '\n' && c != EOF)
            ;
        fputs("Loi: du lieu qua dai.\n", out);
        return -1;
    }
    buffer[strcspn(buffer, "\r\n")] = '\0';
    return 0;
}

static int read_choice(FILE *in, FILE *out)
{
    char line[16];
    char *end;
    long choice;

    if (read_line(in, out, "Chon: ", line, sizeof line) < 0)
        return feof(in) ? -1 : -2;
    choice = strtol(line, &end, 10);
    if (*line == '\0' || *end != '\0' || choice < 0 || choice > 15) {
        fputs("Loi: lua chon khong hop le.\n", out);
        return -2;
    }
    return (int)choice;
}

static void print_model(const Model *model, FILE *out)
{
    if (model->n_houses == 0) {
        fputs("Chua co nha.\n", out);
        return;
    }
    for (size_t i = 0; i < model->n_houses; i++) {
        const House *house = &model->houses[i];
        fprintf(out, "Nha: %s\n", house->name);
        for (size_t j = 0; j < house->n_rooms; j++)
            fprintf(out, "  Phong: %s\n", house->rooms[j].name);
    }
}

static void add_house(Model *model, FILE *in, FILE *out)
{
    char name[MODEL_NAME_LEN];

    if (read_line(in, out, "Ten nha: ", name, sizeof name) < 0)
        return;
    if (model_add_house(model, name))
        fputs("Da them nha.\n", out);
    else
        fputs("Loi: khong the them nha.\n", out);
}

static void rename_house(Model *model, FILE *in, FILE *out)
{
    char old_name[MODEL_NAME_LEN];
    char new_name[MODEL_NAME_LEN];

    if (read_line(in, out, "Ten nha cu: ", old_name, sizeof old_name) < 0 ||
        read_line(in, out, "Ten nha moi: ", new_name, sizeof new_name) < 0)
        return;
    if (model_rename_house(model, old_name, new_name) == 0)
        fputs("Da sua nha.\n", out);
    else
        fputs("Loi: khong the sua nha.\n", out);
}

static void remove_house(Model *model, FILE *in, FILE *out)
{
    char name[MODEL_NAME_LEN];

    if (read_line(in, out, "Ten nha: ", name, sizeof name) < 0)
        return;
    if (model_remove_house(model, name) == 0)
        fputs("Da xoa nha.\n", out);
    else
        fputs("Loi: khong tim thay nha.\n", out);
}

static House *read_house(Model *model, FILE *in, FILE *out,
                         char name[MODEL_NAME_LEN])
{
    if (read_line(in, out, "Ten nha: ", name, MODEL_NAME_LEN) < 0)
        return NULL;
    return model_find_house(model, name);
}

static void add_room(Model *model, FILE *in, FILE *out)
{
    char house_name[MODEL_NAME_LEN];
    char room_name[MODEL_NAME_LEN];
    House *house = read_house(model, in, out, house_name);

    if (!house) {
        fputs("Loi: khong tim thay nha.\n", out);
        return;
    }
    if (read_line(in, out, "Ten phong: ", room_name, sizeof room_name) < 0)
        return;
    if (house_add_room(house, room_name))
        fputs("Da them phong.\n", out);
    else
        fputs("Loi: khong the them phong.\n", out);
}

static void rename_room(Model *model, FILE *in, FILE *out)
{
    char house_name[MODEL_NAME_LEN];
    char old_name[MODEL_NAME_LEN];
    char new_name[MODEL_NAME_LEN];
    House *house = read_house(model, in, out, house_name);

    if (!house) {
        fputs("Loi: khong tim thay nha.\n", out);
        return;
    }
    if (read_line(in, out, "Ten phong cu: ", old_name, sizeof old_name) < 0 ||
        read_line(in, out, "Ten phong moi: ", new_name, sizeof new_name) < 0)
        return;
    if (house_rename_room(house, old_name, new_name) == 0)
        fputs("Da sua phong.\n", out);
    else
        fputs("Loi: khong the sua phong.\n", out);
}

static void remove_room(Model *model, FILE *in, FILE *out)
{
    char house_name[MODEL_NAME_LEN];
    char room_name[MODEL_NAME_LEN];
    House *house = read_house(model, in, out, house_name);

    if (!house) {
        fputs("Loi: khong tim thay nha.\n", out);
        return;
    }
    if (read_line(in, out, "Ten phong: ", room_name, sizeof room_name) < 0)
        return;
    if (house_remove_room(house, room_name) == 0)
        fputs("Da xoa phong.\n", out);
    else
        fputs("Loi: khong tim thay phong.\n", out);
}

/* B7: quét LAN -> chọn thiết bị -> thêm vào phòng (kèm ip/port). */
static void scan_and_add(Model *model, FILE *in, FILE *out)
{
    DiscoveredDevice found[SCAN_MAX];
    char line[32];
    char *end;
    long pick;
    int n, i;

    n = client_scan(model->app_id, found, SCAN_MAX);
    if (n < 0) {
        fputs("Loi: quet that bai.\n", out);
        return;
    }
    if (n == 0) {
        /* Broadcast co the khong toi thiet bi (VD: app chay trong WSL2 NAT).
         * Cho phep nhap IP:port thu cong; ESP32/device_sim van tra loi unicast. */
        char manual[96];
        fputs("Khong tim thay thiet bi nao.\n"
              "Nhap IP:port thu cong (vd 192.168.1.50:50001), Enter de bo qua: ", out);
        if (read_line(in, out, "", manual, sizeof manual) < 0 || manual[0] == '\0')
            return;
        {
            char id[MODEL_ID_LEN] = "", type[MODEL_TYPE_LEN] = "";
            char ip[MODEL_IP_LEN] = "";
            int port = PROTO_TCP_PORT;
            if (sscanf(manual, "%63[^:]:%d", ip, &port) != 2) {
                /* Chi co IP -> dung port TCP mac dinh 50001 */
                if (strlen(manual) >= sizeof ip || strchr(manual, ':')) {
                    fputs("Loi: dinh dang phai la IP:port.\n", out);
                    return;
                }
                strcpy(ip, manual);
                port = PROTO_TCP_PORT;
            }
            if (port <= 0 || port > 65535) {
                fputs("Loi: port khong hop le.\n", out);
                return;
            }
            fputs("Loai thiet bi:\n1. light\n2. fan\n3. ac\n", out);
            int t = read_choice(in, out);
            snprintf(type, sizeof type, "%s",
                     t == 1 ? "light" : t == 2 ? "fan" : t == 3 ? "ac" : "");
            if (!type[0])
                return;
            /* CONNECT/INFO/SET deu check device_id -> phai nhap dung ID
             * that cua thiet bi (ESP32: ESP32-01, device_sim: LIGHT-01...). */
            if (read_line(in, out, "ID thiet bi (vd ESP32-01): ", id, sizeof id) < 0 ||
                id[0] == '\0')
                return;
            memset(&found[0], 0, sizeof found[0]);
            snprintf(found[0].id, sizeof found[0].id, "%s", id);
            snprintf(found[0].type, sizeof found[0].type, "%s", type);
            snprintf(found[0].ip, sizeof found[0].ip, "%s", ip);
            found[0].port = port;
            n = 1;
            fprintf(out, "1. %s (%s) %s:%d\n", found[0].id, found[0].type,
                    found[0].ip, found[0].port);
        }
    }
    for (i = 0; i < n; i++)
        fprintf(out, "%d. %s (%s) %s:%d\n", i + 1,
                found[i].id, found[i].type, found[i].ip, found[i].port);

    if (read_line(in, out, "Chon so: ", line, sizeof line) < 0)
        return;
    pick = strtol(line, &end, 10);
    if (*line == '\0' || *end != '\0' || pick < 1 || pick > n) {
        fputs("Loi: lua chon khong hop le.\n", out);
        return;
    }

    {
        char house_name[MODEL_NAME_LEN];
        char room_name[MODEL_NAME_LEN];
        House *house;
        Room *room;
        DeviceRef ref;

        if (read_line(in, out, "Ten nha: ", house_name, sizeof house_name) < 0 ||
            read_line(in, out, "Ten phong: ", room_name, sizeof room_name) < 0)
            return;
        house = model_find_house(model, house_name);
        if (!house) {
            fputs("Loi: khong tim thay nha.\n", out);
            return;
        }
        room = house_find_room(house, room_name);
        if (!room) {
            fputs("Loi: khong tim thay phong.\n", out);
            return;
        }
        memset(&ref, 0, sizeof ref);
        snprintf(ref.id, sizeof ref.id, "%s", found[pick - 1].id);
        snprintf(ref.type, sizeof ref.type, "%s", found[pick - 1].type);
        snprintf(ref.ip, sizeof ref.ip, "%s", found[pick - 1].ip);
        ref.port = found[pick - 1].port;
        if (room_add_device(room, &ref))
            fputs("Da them thiet bi.\n", out);
        else
            fputs("Loi: khong the them thiet bi (trung id?).\n", out);
    }
}

/* Gom mọi DeviceRef trong model (tối đa max). Trả số lượng. */
static int collect_refs(Model *model, DeviceRef *refs[], int max)
{
    int n = 0;

    for (size_t h = 0; h < model->n_houses && n < max; h++)
        for (size_t r = 0; r < model->houses[h].n_rooms && n < max; r++)
            for (size_t d = 0; d < model->houses[h].rooms[r].n_devices && n < max; d++)
                refs[n++] = &model->houses[h].rooms[r].devices[d];
    return n;
}

static void print_refs(DeviceRef *refs[], int n, FILE *out)
{
    for (int i = 0; i < n; i++)
        fprintf(out, "%d. %s (%s) %s:%d\n", i + 1,
                refs[i]->id, refs[i]->type, refs[i]->ip, refs[i]->port);
}

/* B10: lỗi mạng -> thông báo theo errno (timeout / từ chối / chung). */
static void print_net_error(FILE *out)
{
    if (errno == ETIMEDOUT || errno == EAGAIN || errno == EWOULDBLOCK)
        fputs("Loi: thiet bi khong phan hoi (timeout).\n", out);
    else if (errno == ECONNREFUSED)
        fputs("Loi: thiet bi tu choi ket noi.\n", out);
    else
        fputs("Loi: khong ket noi duoc.\n", out);
}

/* B8: chọn thiết bị trong model -> CONNECT -> lưu token vào DeviceRef. */
static void connect_device_menu(Model *model, FILE *in, FILE *out)
{
    DeviceRef *refs[128];
    char line[32], password[MODEL_TOKEN_LEN * 2];
    char token[MODEL_TOKEN_LEN];
    char *end;
    long pick;
    int n;

    n = collect_refs(model, refs, 128);
    if (n == 0) {
        fputs("Chua co thiet bi nao.\n", out);
        return;
    }
    print_refs(refs, n, out);

    if (read_line(in, out, "Chon so: ", line, sizeof line) < 0)
        return;
    pick = strtol(line, &end, 10);
    if (*line == '\0' || *end != '\0' || pick < 1 || pick > n) {
        fputs("Loi: lua chon khong hop le.\n", out);
        return;
    }
    if (read_line(in, out, "Mat khau: ", password, sizeof password) < 0)
        return;

    {
        DeviceRef *ref = refs[pick - 1];
        int rc = client_connect_device(ref->ip, ref->port, ref->id,
                                       model->app_id, password,
                                       token, sizeof token, 3000);
        if (rc == ST_OK) {
            snprintf(ref->token, sizeof ref->token, "%s", token);
            fputs("Da ket noi.\n", out);
        } else if (rc > 0) {
            fprintf(out, "Loi: %s\n", proto_status_text(rc));
        } else {
            print_net_error(out);
        }
    }
}

/* B9: chọn thiết bị -> PASSWD old/new -> xoá token (phải CONNECT lại). */
static void change_password_menu(Model *model, FILE *in, FILE *out)
{
    DeviceRef *refs[128];
    char line[32], old_pw[MODEL_TOKEN_LEN * 2], new_pw[MODEL_TOKEN_LEN * 2];
    char *end;
    long pick;
    int n, rc;

    n = collect_refs(model, refs, 128);
    if (n == 0) {
        fputs("Chua co thiet bi nao.\n", out);
        return;
    }
    print_refs(refs, n, out);

    if (read_line(in, out, "Chon so: ", line, sizeof line) < 0)
        return;
    pick = strtol(line, &end, 10);
    if (*line == '\0' || *end != '\0' || pick < 1 || pick > n) {
        fputs("Loi: lua chon khong hop le.\n", out);
        return;
    }
    {
        DeviceRef *ref = refs[pick - 1];
        if (ref->token[0] == '\0') {
            fputs("Loi: hay ket noi thiet bi truoc (menu 9).\n", out);
            return;
        }
        if (read_line(in, out, "Mat khau cu: ", old_pw, sizeof old_pw) < 0 ||
            read_line(in, out, "Mat khau moi: ", new_pw, sizeof new_pw) < 0)
            return;
        if (strcmp(old_pw, new_pw) == 0) {
            fputs("Loi: mat khau moi trung mat khau cu.\n", out);
            return;
        }
        rc = client_passwd_device(ref->ip, ref->port, ref->id,
                                  model->app_id, ref->token,
                                  old_pw, new_pw, 3000);
        if (rc == ST_OK) {
            /* server đã huỷ mọi token của app -> bắt CONNECT lại */
            ref->token[0] = '\0';
            fputs("Da doi mat khau. Hay ket noi lai (menu 9).\n", out);
        } else if (rc > 0) {
            fprintf(out, "Loi: %s\n", proto_status_text(rc));
        } else {
            print_net_error(out);
        }
    }
}

static void control_device_menu(Model *model, FILE *in, FILE *out)
{
    DeviceRef *refs[128];
    char line[32];
    char value[8];
    char *end;
    long pick;
    int n, choice, rc;
    const char *key;

    n = collect_refs(model, refs, 128);
    if (n == 0) {
        fputs("Chua co thiet bi nao.\n", out);
        return;
    }
    print_refs(refs, n, out);
    if (read_line(in, out, "Chon so: ", line, sizeof line) < 0)
        return;
    pick = strtol(line, &end, 10);
    if (*line == '\0' || *end != '\0' || pick < 1 || pick > n) {
        fputs("Loi: lua chon khong hop le.\n", out);
        return;
    }

    DeviceRef *ref = refs[pick - 1];
    if (ref->token[0] == '\0') {
        fputs("Loi: hay ket noi thiet bi truoc (menu 9).\n", out);
        return;
    }

    if (strcmp(ref->type, "light") == 0) {
        fputs("1. Bat den\n2. Tat den\n0. Quay lai\n", out);
        choice = read_choice(in, out);
        if (choice == 1) {
            key = "power";
            strcpy(value, "on");
        } else if (choice == 2) {
            key = "power";
            strcpy(value, "off");
        } else {
            return;
        }
    } else if (strcmp(ref->type, "fan") == 0) {
        fputs("1. Bat quat\n2. Tat quat\n3. Dat toc do\n0. Quay lai\n", out);
        choice = read_choice(in, out);
        if (choice == 1) {
            key = "power";
            strcpy(value, "on");
        } else if (choice == 2) {
            key = "power";
            strcpy(value, "off");
        } else if (choice == 3) {
            if (read_line(in, out, "Toc do (1-3): ", line, sizeof line) < 0)
                return;
            long speed = strtol(line, &end, 10);
            if (*line == '\0' || *end != '\0' || speed < 1 || speed > 3) {
                fputs("Loi: toc do phai tu 1 den 3.\n", out);
                return;
            }
            key = "speed";
            snprintf(value, sizeof value, "%ld", speed);
        } else {
            return;
        }
    } else {
        fputs("Loi: hien chi ho tro dieu khien den va quat.\n", out);
        return;
    }

    rc = client_send_set(ref->ip, ref->port, ref->id,
                         model->app_id, ref->token, key, value, 3000);
    if (rc == ST_OK)
        fputs("Da cap nhat thiet bi.\n", out);
    else if (rc > 0)
        fprintf(out, "Loi: %s\n", proto_status_text(rc));
    else
        print_net_error(out);
}

static int parse_info_number(const char *text, int max, int *value)
{
    char *end;
    long parsed;

    errno = 0;
    parsed = strtol(text, &end, 10);
    if (text[0] == '\0' || *end != '\0' || errno == ERANGE ||
        parsed < 0 || parsed > max)
        return -1;
    *value = (int)parsed;
    return 0;
}

static int parse_device_info(char *info, char *type, size_t type_cap,
                             int *on, int *power)
{
    char *saveptr;
    char *field;
    int have_type = 0, have_on = 0, have_power = 0;

    for (field = strtok_r(info, " ", &saveptr); field;
         field = strtok_r(NULL, " ", &saveptr)) {
        char *value = strchr(field, '=');

        if (!value)
            return -1;
        *value++ = '\0';
        if (strcmp(field, "type") == 0) {
            size_t len = strlen(value);
            if (len == 0 || len >= type_cap)
                return -1;
            memcpy(type, value, len + 1);
            have_type = 1;
        } else if (strcmp(field, "on") == 0) {
            if (parse_info_number(value, 1, on) < 0)
                return -1;
            have_on = 1;
        } else if (strcmp(field, "power") == 0) {
            if (parse_info_number(value, INT_MAX, power) < 0)
                return -1;
            have_power = 1;
        }
    }
    return have_type && have_on && have_power ? 0 : -1;
}

static void show_device_details_menu(Model *model, FILE *in, FILE *out)
{
    DeviceRef *refs[128];
    char line[32], info[PROTO_MAX_LINE], type[MODEL_TYPE_LEN];
    char *end;
    long pick;
    int n, rc, on, power;

    n = collect_refs(model, refs, 128);
    if (n == 0) {
        fputs("Chua co thiet bi nao.\n", out);
        return;
    }
    print_refs(refs, n, out);
    if (read_line(in, out, "Chon so: ", line, sizeof line) < 0)
        return;
    pick = strtol(line, &end, 10);
    if (*line == '\0' || *end != '\0' || pick < 1 || pick > n) {
        fputs("Loi: lua chon khong hop le.\n", out);
        return;
    }

    DeviceRef *ref = refs[pick - 1];
    if (ref->token[0] == '\0') {
        fputs("Loi: hay ket noi thiet bi truoc (menu 9).\n", out);
        return;
    }
    rc = client_get_info(ref->ip, ref->port, ref->id, model->app_id,
                         ref->token, info, sizeof info, 3000);
    if (rc == ST_OK) {
        if (parse_device_info(info, type, sizeof type, &on, &power) < 0) {
            fputs("Loi: thong tin thiet bi khong hop le.\n", out);
            return;
        }
        fputs("ID         LOAI     TRANG THAI   CONG SUAT (W)\n", out);
        fprintf(out, "%-10s %-8s %-12s %d\n", ref->id, type,
                on ? "BAT" : "TAT", power);
    } else if (rc > 0) {
        fprintf(out, "Loi: %s\n", proto_status_text(rc));
    } else {
        print_net_error(out);
    }
}

/* B14: chọn thiết bị -> chọn kỳ DAY/MONTH/YEAR -> nhập key -> STATS
 * -> in giờ hoạt động, kWh và tiền điện ước tính. */
static void stats_menu(Model *model, FILE *in, FILE *out)
{
    DeviceRef *refs[128];
    char line[64], stats[128], period[8], key[16];
    char *end;
    long pick;
    int n, rc, pchoice;
    double hours, kwh, cost;

    n = collect_refs(model, refs, 128);
    if (n == 0) {
        fputs("Chua co thiet bi nao.\n", out);
        return;
    }
    print_refs(refs, n, out);
    if (read_line(in, out, "Chon so: ", line, sizeof line) < 0)
        return;
    pick = strtol(line, &end, 10);
    if (*line == '\0' || *end != '\0' || pick < 1 || pick > n) {
        fputs("Loi: lua chon khong hop le.\n", out);
        return;
    }

    DeviceRef *ref = refs[pick - 1];
    if (ref->token[0] == '\0') {
        fputs("Loi: hay ket noi thiet bi truoc (menu 9).\n", out);
        return;
    }

    fputs("Ky thong ke:\n1. Ngay (YYYY-MM-DD)\n2. Thang (YYYY-MM)\n"
          "3. Nam (YYYY)\n0. Quay lai\n", out);
    pchoice = read_choice(in, out);
    if (pchoice == 1)
        snprintf(period, sizeof period, "DAY");
    else if (pchoice == 2)
        snprintf(period, sizeof period, "MONTH");
    else if (pchoice == 3)
        snprintf(period, sizeof period, "YEAR");
    else
        return;

    {
        char prompt[64];
        snprintf(prompt, sizeof prompt, "Nhap key %s: ", period);
        if (read_line(in, out, prompt, key, sizeof key) < 0)
            return;
    }

    rc = client_get_stats(ref->ip, ref->port, ref->id, model->app_id,
                          ref->token, period, key, stats, sizeof stats, 3000);
    if (rc == ST_OK) {
        if (sscanf(stats, "hours=%lf kwh=%lf", &hours, &kwh) != 2 ||
            !isfinite(hours) || !isfinite(kwh) || hours < 0 || kwh < 0) {
            fputs("Loi: du lieu thong ke khong hop le.\n", out);
            return;
        }
        cost = kwh * ELECTRICITY_PRICE_VND;
        fprintf(out, "Thoi gian hoat dong: %.2f gio\n", hours);
        fprintf(out, "Dien nang uoc tinh:  %.3f kWh\n", kwh);
        fprintf(out, "Tien dien (gia %d d/kWh): %.0f VND\n",
                (int)ELECTRICITY_PRICE_VND, cost);
    } else if (rc > 0) {
        fprintf(out, "Loi: %s\n", proto_status_text(rc));
    } else {
        print_net_error(out);
    }
}

/* B16: mã ANSI cho màn hình tổng quan. */
#define ANSI_BOLD   "\x1b[1m"
#define ANSI_GREEN  "\x1b[32m"
#define ANSI_RED    "\x1b[31m"
#define ANSI_YELLOW "\x1b[33m"
#define ANSI_DIM    "\x1b[2m"
#define ANSI_RESET  "\x1b[0m"

/* B16: màn hình tổng quan — gọi INFO từng thiết bị đã kết nối, in
 * bảng màu ANSI: xanh = BAT, đỏ = TAT, vàng = offline/lỗi. */
static void dashboard_menu(Model *model, FILE *in, FILE *out)
{
    DeviceRef *refs[128];
    char info[PROTO_MAX_LINE], type[MODEL_TYPE_LEN];
    int n = collect_refs(model, refs, 128);
    int on, power, rc;

    (void)in;
    if (n == 0) {
        fputs("Chua co thiet bi nao.\n", out);
        return;
    }
    fprintf(out, "%s%-10s %-6s %-10s %s%s\n", ANSI_BOLD, "ID", "LOAI",
            "TRANG THAI", "CONG SUAT", ANSI_RESET);
    for (int i = 0; i < n; i++) {
        DeviceRef *ref = refs[i];
        const char *status;
        const char *color = ANSI_DIM;

        if (ref->token[0] == '\0') {
            status = "chua ket noi";
        } else {
            rc = client_get_info(ref->ip, ref->port, ref->id,
                                 model->app_id, ref->token,
                                 info, sizeof info, 1500);
            if (rc == ST_OK &&
                parse_device_info(info, type, sizeof type, &on, &power) == 0) {
                if (on) {
                    status = "BAT";
                    color = ANSI_GREEN;
                } else {
                    status = "TAT";
                    color = ANSI_RED;
                }
                fprintf(out, "%-10s %-6s %s%-10s%s %d W\n",
                        ref->id, type, color, status, ANSI_RESET, power);
                continue;
            }
            status = "offline";
            color = ANSI_YELLOW;
        }
        fprintf(out, "%-10s %-6s %s%-10s%s -\n",
                ref->id, ref->type, color, status, ANSI_RESET);
    }
}

/* B16: menu hẹn giờ — chọn thiết bị -> ON/OFF <giây> hoặc CANCEL. */
static void timer_menu(Model *model, FILE *in, FILE *out)
{
    DeviceRef *refs[128];
    char line[32], action[8];
    char *end;
    long pick, seconds;
    int n, choice, rc;

    n = collect_refs(model, refs, 128);
    if (n == 0) {
        fputs("Chua co thiet bi nao.\n", out);
        return;
    }
    print_refs(refs, n, out);
    if (read_line(in, out, "Chon so: ", line, sizeof line) < 0)
        return;
    pick = strtol(line, &end, 10);
    if (*line == '\0' || *end != '\0' || pick < 1 || pick > n) {
        fputs("Loi: lua chon khong hop le.\n", out);
        return;
    }

    DeviceRef *ref = refs[pick - 1];
    if (ref->token[0] == '\0') {
        fputs("Loi: hay ket noi thiet bi truoc (menu 9).\n", out);
        return;
    }

    fputs("Hen gio:\n1. Bat sau N giay\n2. Tat sau N giay\n"
          "3. Huy hen gio\n0. Quay lai\n", out);
    choice = read_choice(in, out);
    seconds = 0;
    if (choice == 1 || choice == 2) {
        snprintf(action, sizeof action, "%s", choice == 1 ? "ON" : "OFF");
        if (read_line(in, out, "So giay (1-86400): ", line, sizeof line) < 0)
            return;
        seconds = strtol(line, &end, 10);
        if (*line == '\0' || *end != '\0' || seconds < 1 || seconds > 86400) {
            fputs("Loi: so giay khong hop le.\n", out);
            return;
        }
    } else if (choice == 3) {
        snprintf(action, sizeof action, "CANCEL");
    } else {
        if (choice != 0)
            fputs("Loi: lua chon khong hop le.\n", out);
        return;
    }

    rc = client_send_timer(ref->ip, ref->port, ref->id,
                           model->app_id, ref->token,
                           action, seconds, 3000);
    if (rc == ST_OK)
        fputs("Da dat hen gio.\n", out);
    else if (rc > 0)
        fprintf(out, "Loi: %s\n", proto_status_text(rc));
    else
        print_net_error(out);
}

int ui_menu(Model *model, FILE *in, FILE *out)
{
    if (!model || !in || !out)
        return -1;
    for (;;) {
        fputs("\n1. Xem nha/phong\n"
              "2. Them nha\n"
              "3. Sua ten nha\n"
              "4. Xoa nha\n"
              "5. Them phong\n"
              "6. Sua ten phong\n"
              "7. Xoa phong\n"
              "8. Quet & them thiet bi\n"
              "9. Ket noi thiet bi\n"
              "10. Doi mat khau thiet bi\n"
              "11. Dieu khien den/quat\n"
              "12. Xem chi tiet thiet bi\n"
              "13. Thong ke dien nang\n"
              "14. Tong quan thiet bi\n"
              "15. Hen gio thiet bi\n"
              "0. Thoat\n", out);
        int choice = read_choice(in, out);
        switch (choice) {
        case 0:
            return 0;
        case 1:
            print_model(model, out);
            break;
        case 2:
            add_house(model, in, out);
            break;
        case 3:
            rename_house(model, in, out);
            break;
        case 4:
            remove_house(model, in, out);
            break;
        case 5:
            add_room(model, in, out);
            break;
        case 6:
            rename_room(model, in, out);
            break;
        case 7:
            remove_room(model, in, out);
            break;
        case 8:
            scan_and_add(model, in, out);
            break;
        case 9:
            connect_device_menu(model, in, out);
            break;
        case 10:
            change_password_menu(model, in, out);
            break;
        case 11:
            control_device_menu(model, in, out);
            break;
        case 12:
            show_device_details_menu(model, in, out);
            break;
        case 13:
            stats_menu(model, in, out);
            break;
        case 14:
            dashboard_menu(model, in, out);
            break;
        case 15:
            timer_menu(model, in, out);
            break;
        default:
            if (choice == -1)
                return 0;
            break;
        }
    }
}
