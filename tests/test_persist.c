#include "test.h"
#include "persist.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static Device make_dev(const char *id)
{
    Device d;
    memset(&d, 0, sizeof d);
    d.type = DEV_LIGHT;
    snprintf(d.id, sizeof d.id, "%s", id);
    snprintf(d.password, sizeof d.password, "1234");
    pthread_mutex_init(&d.lock, NULL);
    energy_meter_init(&d.meter, time(NULL));
    return d;
}

/* A17: lưu -> sửa -> load lại phải khôi phục đúng số liệu. */
static void test_save_load_roundtrip(void)
{
    static Device devs[2];
    DeviceList list = { devs, 2 };
    const char *path = "/tmp/test_persist.energy";
    double h, k;

    devs[0] = make_dev("LIGHT-01");
    devs[1] = make_dev("FAN-01");

    /* giả lập số liệu: LIGHT-01 đã chạy 40 Wh / 1 giờ hôm nay */
    energy_meter_update(&devs[0].meter, 40.0, devs[0].meter.ts);
    devs[0].meter.total_wh = 123.5;
    devs[0].meter.total_sec_on = 7200.0;
    devs[0].meter.cur.wh = 40.0;
    devs[0].meter.cur.sec_on = 3600.0;
    devs[0].power_w = 40;

    CHECK(persist_save(path, &list) == 0);

    /* xoá số liệu rồi load lại */
    energy_meter_free(&devs[0].meter);
    memset(&devs[0].meter, 0, sizeof devs[0].meter);
    devs[0].power_w = 40;
    CHECK(persist_load(path, &list) == 0);

    CHECK(devs[0].meter.total_wh == 123.5);
    CHECK(devs[0].meter.total_sec_on == 7200.0);
    CHECK(devs[0].meter.cur.wh == 40.0);
    CHECK(devs[0].meter.cur.sec_on == 3600.0);
    CHECK(energy_stats(&devs[0].meter, "DAY", devs[0].meter.cur.date,
                       &h, &k) == 0);
    CHECK(k > 0.03);                /* 40 Wh = 0.04 kWh */
    /* FAN-01 không có dữ liệu giả -> vẫn 0 */
    CHECK(devs[1].meter.total_wh == 0.0);

    /* load file không tồn tại -> ok, không crash */
    CHECK(persist_load("/tmp/khong_ton_tai.energy", &list) == 0);
    /* tham số sai -> -1 */
    CHECK(persist_save(NULL, &list) == -1);
    CHECK(persist_load(NULL, &list) == -1);

    remove(path);
    energy_meter_free(&devs[0].meter);
    energy_meter_free(&devs[1].meter);
    pthread_mutex_destroy(&devs[0].lock);
    pthread_mutex_destroy(&devs[1].lock);
}

/* B19: lỗi I/O — path không ghi được, file rác bỏ qua dòng xấu. */
static void test_persist_errors(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    const char *bad = "/no_such_dir_xyz/e.energy";
    const char *path = "/tmp/test_persist2.energy";
    FILE *f;

    devs[0] = make_dev("LIGHT-01");

    CHECK(persist_save(bad, &list) == -1);
    CHECK(persist_save(path, NULL) == -1);

    /* file hỗn hợp: comment, dòng trống, dòng thiếu trường, id lạ,
     * và 1 dòng hợp lệ -> chỉ dòng hợp lệ được nạp */
    f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) {
        fputs("# comment\n\nrac khong du truong\n"
              "KHONG-CO 1 2 2026-01-01 3 4\n"
              "LIGHT-01 10.5 100.25 2026-01-02 5.5 50.5\n", f);
        fclose(f);
    }
    CHECK(persist_load(path, &list) == 0);
    CHECK(devs[0].meter.total_wh == 10.5);
    CHECK(devs[0].meter.total_sec_on == 100.25);
    CHECK(devs[0].meter.cur.wh == 5.5);
    CHECK(devs[0].meter.cur.sec_on == 50.5);

    remove(path);
    energy_meter_free(&devs[0].meter);
    pthread_mutex_destroy(&devs[0].lock);
}

int main(void)
{
    RUN(test_save_load_roundtrip);
    RUN(test_persist_errors);
    return TEST_DONE();
}
