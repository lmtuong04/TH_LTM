#include "test.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *CONF = "build/test_config.conf";

static void write_conf(const char *content)
{
    FILE *f = fopen(CONF, "w");
    CHECK(f != NULL);
    if (f) {
        fputs(content, f);
        fclose(f);
    }
}

static void test_load_save(void)
{
    static Device devs[3];
    DeviceList list = { devs, 3 };
    size_t n = 0;
    Device *loaded;

    memset(devs, 0, sizeof devs);
    for (int k = 0; k < 3; k++)
        for (int j = 0; j < DEV_GPIO_MAX; j++)
            devs[k].gpio[j] = -1;
    devs[0].type = DEV_LIGHT;
    strcpy(devs[0].id, "LIGHT-01");
    strcpy(devs[0].name, "Den_khach");
    strcpy(devs[0].password, "1234");
    devs[0].gpio[0] = 17;
    devs[1].type = DEV_FAN;
    strcpy(devs[1].id, "FAN-01");
    strcpy(devs[1].name, "Quat");
    strcpy(devs[1].password, "5678");
    devs[1].gpio[0] = 18;
    devs[1].fan_speed = 2;
    devs[2].type = DEV_AC;
    strcpy(devs[2].id, "AC-01");
    strcpy(devs[2].name, "Dieu_hoa");
    strcpy(devs[2].password, "9999");
    devs[2].gpio[0] = 5; devs[2].gpio[1] = 6; devs[2].gpio[2] = 13;
    devs[2].ac_mode = AC_HEAT;
    devs[2].ac_temp = 28;

    CHECK(config_save(CONF, &list) == 0);
    loaded = config_load(CONF, &n);
    CHECK(loaded != NULL);
    CHECK(n == 3);
    if (loaded && n == 3) {
        CHECK_STR(loaded[0].id, "LIGHT-01");
        CHECK(loaded[0].type == DEV_LIGHT);
        CHECK(loaded[0].gpio[0] == 17);
        CHECK(loaded[0].gpio[1] == -1);
        CHECK_STR(loaded[0].password, "1234");
        CHECK(loaded[1].fan_speed == 1);   /* fan_speed không lưu trong conf */
        CHECK(loaded[2].gpio[2] == 13);
        CHECK(loaded[2].type == DEV_AC);
    }
    free(loaded);

    /* comment + dòng trống bị bỏ qua */
    write_conf("# comment\n\nLIGHT-09 light Den 0000 4\n");
    loaded = config_load(CONF, &n);
    CHECK(loaded != NULL && n == 1);
    if (loaded) {
        CHECK_STR(loaded[0].id, "LIGHT-09");
        CHECK(loaded[0].gpio[0] == 4);
    }
    free(loaded);

    /* dòng sai -> NULL */
    write_conf("LIGHT-01 sai_type Ten 1234 17\n");
    CHECK(config_load(CONF, &n) == NULL);
    write_conf("LIGHT-01 light Ten 1234 17,18,19,20\n"); /* quá 3 gpio */
    CHECK(config_load(CONF, &n) == NULL);
    write_conf("LIGHT-01 light Ten 1234 abc\n");          /* gpio không phải số */
    CHECK(config_load(CONF, &n) == NULL);

    /* gpio "-" -> không chân nào, hợp lệ */
    write_conf("LIGHT-01 light Ten 1234 -\n");
    loaded = config_load(CONF, &n);
    CHECK(loaded != NULL && n == 1);
    if (loaded) {
        CHECK(loaded[0].gpio[0] == -1);
        free(loaded);
    }

    /* gpio âm / chuỗi quá dài -> parse_gpio -1 */
    write_conf("LIGHT-01 light Ten 1234 -1\n");
    CHECK(config_load(CONF, &n) == NULL);
    write_conf("LIGHT-01 light Ten 1234 9999999999999999999999999999999999999999\n");
    CHECK(config_load(CONF, &n) == NULL);

    /* file không tồn tại -> NULL */
    CHECK(config_load("build/khong_ton_tai.conf", &n) == NULL);

    /* save: tham số sai / path không ghi được -> -1 */
    CHECK(config_save(NULL, &list) == -1);
    CHECK(config_save("/no_such_dir_xyz/x.conf", &list) == -1);
    {
        DeviceList empty2 = { NULL, 0 };
        CHECK(config_save(CONF, NULL) == -1);
        (void)empty2;
    }

    /* save với list rỗng vẫn tạo file; load file rỗng -> NULL (0 thiết bị) */
    {
        DeviceList empty = { NULL, 0 };
        CHECK(config_save(CONF, &empty) == 0);
        CHECK(config_load(CONF, &n) == NULL);
    }

    remove(CONF);
}

int main(void)
{
    RUN(test_load_save);
    return TEST_DONE();
}
