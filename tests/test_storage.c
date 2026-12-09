#include "test.h"
#include "model.h"
#include "storage.h"

#include <unistd.h>

static void test_storage_round_trip(void)
{
    const char *path = "/tmp/th_ltm_storage_test.txt";
    Model original;
    Model loaded;
    House *house;
    Room *room;
    DeviceRef device = {0};

    model_init(&original);
    house = model_add_house(&original, "Nha 1");
    room = house_add_room(house, "Phong khach");
    snprintf(device.id, sizeof device.id, "LIGHT-01");
    snprintf(device.type, sizeof device.type, "light");
    snprintf(device.ip, sizeof device.ip, "192.168.1.10");
    device.port = 50001;
    snprintf(device.token, sizeof device.token, "token-abc");
    CHECK(room_add_device(room, &device) != NULL);
    snprintf(device.id, sizeof device.id, "FAN-01");
    device.token[0] = '\0';
    CHECK(room_add_device(room, &device) != NULL);
    CHECK(storage_save(path, &original) == 0);
    CHECK(strlen(original.app_id) == MODEL_APP_ID_LEN - 1);

    model_init(&loaded);
    CHECK(storage_load(path, &loaded) == 0);
    if (loaded.app_id[0]) {
        CHECK_STR(loaded.app_id, original.app_id);
        CHECK(loaded.n_houses == 1);
        CHECK_STR(loaded.houses[0].name, "Nha 1");
        CHECK(loaded.houses[0].n_rooms == 1);
        CHECK_STR(loaded.houses[0].rooms[0].name, "Phong khach");
        CHECK(loaded.houses[0].rooms[0].n_devices == 2);
        CHECK_STR(loaded.houses[0].rooms[0].devices[0].id, "LIGHT-01");
        CHECK_STR(loaded.houses[0].rooms[0].devices[0].token, "token-abc");
        CHECK(loaded.houses[0].rooms[0].devices[0].port == 50001);
        CHECK_STR(loaded.houses[0].rooms[0].devices[1].id, "FAN-01");
        CHECK_STR(loaded.houses[0].rooms[0].devices[1].token, "");
    }

    CHECK(storage_save(path, &loaded) == 0);
    CHECK(storage_load(path, &original) == 0);
    CHECK_STR(original.app_id, loaded.app_id);
    model_free(&loaded);
    model_free(&original);
    CHECK(unlink(path) == 0);
}

static void test_storage_missing_file_generates_id(void)
{
    const char *path = "/tmp/th_ltm_storage_missing.txt";
    Model model;

    unlink(path);
    model_init(&model);
    CHECK(storage_load(path, &model) == 0);
    CHECK(strlen(model.app_id) == MODEL_APP_ID_LEN - 1);
    CHECK(model.n_houses == 0);
    model_free(&model);
}

static void test_storage_rejects_invalid_file(void)
{
    const char *path = "/tmp/th_ltm_storage_invalid.txt";
    Model model;
    FILE *file = fopen(path, "w");

    CHECK(file != NULL);
    if (!file)
        return;
    fputs("APP_ID\tinvalid\n", file);
    CHECK(fclose(file) == 0);
    model_init(&model);
    CHECK(storage_load(path, &model) == -1);
    CHECK(model.n_houses == 0);
    model_free(&model);

    file = fopen(path, "w");
    CHECK(file != NULL);
    if (!file)
        return;
    fputs("APP_ID\t0123456789abcdef0123456789abcdef\n"
          "HOUSE\tNha\n"
          "ROOM\tPhong\n"
          "DEVICE\tLIGHT-01\n", file);
    CHECK(fclose(file) == 0);
    model_init(&model);
    CHECK(storage_load(path, &model) == -1);
    model_free(&model);

    file = fopen(path, "w");
    CHECK(file != NULL);
    if (!file)
        return;
    fputs("APP_ID\t0123456789abcdef0123456789abcdef\n"
          "HOUSE\tNha\n"
          "ROOM\tPhong\n"
          "DEVICE\tLIGHT-01\tlight\t127.0.0.1\tinvalid\ttoken\n", file);
    CHECK(fclose(file) == 0);
    model_init(&model);
    CHECK(storage_load(path, &model) == -1);
    model_free(&model);
    CHECK(unlink(path) == 0);
}

static void test_storage_rejects_invalid_arguments(void)
{
    Model model;

    model_init(&model);
    CHECK(storage_save(NULL, &model) == -1);
    CHECK(storage_save("/tmp/th_ltm_storage_invalid_args.txt", NULL) == -1);
    CHECK(storage_load(NULL, &model) == -1);
    CHECK(storage_load("/tmp/th_ltm_storage_invalid_args.txt", NULL) == -1);
    snprintf(model.app_id, sizeof model.app_id, "not-an-app-id");
    CHECK(storage_save("/tmp/th_ltm_storage_invalid_args.txt", &model) == -1);
    model_free(&model);
}

/* B19: các nhánh từ chối trong storage_load/save. */
static void write_text(const char *path, const char *text)
{
    FILE *file = fopen(path, "w");
    CHECK(file != NULL);
    if (file) {
        fputs(text, file);
        fclose(file);
    }
}

static void expect_load_fail(const char *path)
{
    Model model;
    model_init(&model);
    CHECK(storage_load(path, &model) == -1);
    model_free(&model);
}

static void test_storage_rejects_more(void)
{
    const char *path = "/tmp/th_ltm_storage_more.txt";
    const char *id = "0123456789abcdef0123456789abcdef";
    char content[1024];
    Model model;

    model_init(&model);

    /* save: path không ghi được / thiết bị ghi lỗi (đầy) -> -1 */
    CHECK(storage_save("/no_such_dir_xyz/x.txt", &model) == -1);
    CHECK(storage_save("/dev/full", &model) == -1);

    /* APP_ID trùng / ký tự không phải hex / thiếu APP_ID */
    snprintf(content, sizeof content,
             "APP_ID\t%s\nAPP_ID\t%s\n", id, id);
    write_text(path, content);
    expect_load_fail(path);

    snprintf(content, sizeof content,
             "APP_ID\t0123456789abcdef0123456789abcdeg\n");
    write_text(path, content);
    expect_load_fail(path);

    write_text(path, "HOUSE\tNha\n");
    expect_load_fail(path);

    /* dòng không nhận diện / ROOM trước HOUSE / HOUSE tên rỗng /
     * ROOM tên rỗng / DEVICE sai số trường / trường rỗng / id quá dài */
    snprintf(content, sizeof content, "APP_ID\t%s\nFOO\tbar\n", id);
    write_text(path, content);
    expect_load_fail(path);

    snprintf(content, sizeof content, "APP_ID\t%s\nROOM\tPhong\n", id);
    write_text(path, content);
    expect_load_fail(path);

    snprintf(content, sizeof content, "APP_ID\t%s\nHOUSE\t\n", id);
    write_text(path, content);
    expect_load_fail(path);

    snprintf(content, sizeof content,
             "APP_ID\t%s\nHOUSE\tNha\nROOM\t\n", id);
    write_text(path, content);
    expect_load_fail(path);

    snprintf(content, sizeof content,
             "APP_ID\t%s\nHOUSE\tNha\nROOM\tPhong\n"
             "DEVICE\tLIGHT-01\n", id);
    write_text(path, content);
    expect_load_fail(path);

    snprintf(content, sizeof content,
             "APP_ID\t%s\nHOUSE\tNha\nROOM\tPhong\n"
             "DEVICE\t\tlight\t127.0.0.1\t1\ttok\n", id);
    write_text(path, content);
    expect_load_fail(path);

    snprintf(content, sizeof content,
             "APP_ID\t%s\nHOUSE\tNha\nROOM\tPhong\n"
             "DEVICE\t01234567890123456789012345678901\tlight\t"
             "127.0.0.1\t1\ttok\n", id);
    write_text(path, content);
    expect_load_fail(path);

    /* dòng cuối không có \n -> từ chối */
    snprintf(content, sizeof content, "APP_ID\t%s\nHOUSE\tNha", id);
    write_text(path, content);
    expect_load_fail(path);

    /* path là thư mục -> fopen lỗi không phải ENOENT -> -1 */
    expect_load_fail("/tmp");

    CHECK(unlink(path) == 0);
    model_free(&model);
}

int main(void)
{
    puts("test_storage");
    RUN(test_storage_round_trip);
    RUN(test_storage_missing_file_generates_id);
    RUN(test_storage_rejects_invalid_file);
    RUN(test_storage_rejects_invalid_arguments);
    RUN(test_storage_rejects_more);
    return TEST_DONE();
}
