#define _GNU_SOURCE

#include "test.h"
#include "scheduler.h"

#include <string.h>
#include <time.h>
#include <unistd.h>

#include "hw.h"

static Device make_dev(DeviceType type, const char *id)
{
    Device d;
    memset(&d, 0, sizeof d);
    d.type = type;
    snprintf(d.id, sizeof d.id, "%s", id);
    pthread_mutex_init(&d.lock, NULL);
    energy_meter_init(&d.meter, time(NULL));
    return d;
}

/* A16: timer đã tới hạn -> bật/tắt đúng; chưa hạn -> không đổi. */
static void test_tick_fires(void)
{
    static Device devs[2];
    DeviceList list = { devs, 2 };
    time_t now = time(NULL);

    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01");
    devs[1] = make_dev(DEV_FAN, "FAN-01");
    device_compute_power(&devs[0]);
    device_compute_power(&devs[1]);

    /* LIGHT-01: hẹn bật sau 1 giây (đã quá hạn) */
    devs[0].timer_at = now - 1;
    devs[0].timer_action = 1;
    /* FAN-01: hẹn tắt sau 1 giờ (chưa tới hạn) */
    devs[1].on = 1;
    devs[1].fan_speed = 2;
    device_compute_power(&devs[1]);
    devs[1].timer_at = now + 3600;
    devs[1].timer_action = 2;

    CHECK(scheduler_tick(&list, now) == 1);
    CHECK(devs[0].on == 1 && devs[0].power_w == DEV_LIGHT_W);
    CHECK(devs[0].timer_at == 0 && devs[0].timer_action == 0);
    CHECK(devs[1].on == 1 && devs[1].power_w == DEV_FAN_W2);
    CHECK(devs[1].timer_at == now + 3600);

    /* tick lần nữa: không còn gì để chạy */
    CHECK(scheduler_tick(&list, now) == 0);

    energy_meter_free(&devs[0].meter);
    energy_meter_free(&devs[1].meter);
    pthread_mutex_destroy(&devs[0].lock);
    pthread_mutex_destroy(&devs[1].lock);
}

/* A16: luồng scheduler thật chạy nền, start/stop không treo. */
static void test_scheduler_thread(void)
{
    static Device devs[1];
    DeviceList list = { devs, 1 };
    Scheduler s;
    time_t now = time(NULL);

    devs[0] = make_dev(DEV_LIGHT, "LIGHT-01");
    device_compute_power(&devs[0]);
    devs[0].timer_at = now + 1;      /* 1 giây nữa bật */
    devs[0].timer_action = 1;

    CHECK(scheduler_start(&s, &list) == 0);
    usleep(1500 * 1000);             /* chờ timer chạy */
    CHECK(devs[0].on == 1);
    scheduler_stop(&s);

    energy_meter_free(&devs[0].meter);
    pthread_mutex_destroy(&devs[0].lock);
}

/* B19: biên — list NULL, stop khi chưa start, apply_power FAN/AC. */
static void test_edge_cases(void)
{
    static Device devs[2];
    DeviceList list;
    time_t now = time(NULL);

    CHECK(scheduler_tick(NULL, now) == 0);
    scheduler_wake(NULL);
    {
        Scheduler s;
        memset(&s, 0, sizeof s);
        scheduler_stop(&s);          /* running=0 -> return sớm */
    }

    devs[0] = make_dev(DEV_FAN, "FAN-01");
    devs[1] = make_dev(DEV_AC, "AC-01");
    list.items = devs;
    list.n = 2;

    devs[0].on = 1;
    devs[0].fan_speed = 2;
    device_compute_power(&devs[0]);
    devs[1].on = 1;
    devs[1].ac_mode = AC_COOL;
    devs[1].ac_temp = 26;
    device_compute_power(&devs[1]);

    /* quạt: hẹn TẮT; điều hoà: hẹn BẬT (đã bật sẵn -> vẫn đúng công suất) */
    devs[0].timer_at = now - 1;
    devs[0].timer_action = 2;
    devs[1].timer_at = now - 1;
    devs[1].timer_action = 1;

    CHECK(scheduler_tick(&list, now) == 2);
    CHECK(devs[0].on == 0 && devs[0].power_w == 0);
    CHECK(devs[1].on == 1 && devs[1].power_w == DEV_AC_COOL_W);

    energy_meter_free(&devs[0].meter);
    energy_meter_free(&devs[1].meter);
    pthread_mutex_destroy(&devs[0].lock);
    pthread_mutex_destroy(&devs[1].lock);
}

int main(void)
{
    RUN(test_tick_fires);
    RUN(test_scheduler_thread);
    RUN(test_edge_cases);
    return TEST_DONE();
}
