#include "test.h"
#include "energy.h"

#include <math.h>
#include <string.h>

static time_t mk(int y, int mo, int d, int h, int mi)
{
    struct tm tm;

    memset(&tm, 0, sizeof tm);
    tm.tm_year = y - 1900;
    tm.tm_mon  = mo - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min  = mi;
    tm.tm_isdst = -1;
    return mktime(&tm);
}

static int near(double a, double b)
{
    return fabs(a - b) < 1e-6;
}

static void test_wh_30min(void)
{
    EnergyMeter m;
    time_t t0 = mk(2026, 1, 10, 10, 0);
    double hours, kwh;

    energy_meter_init(&m, t0);
    energy_meter_update(&m, 40.0, t0);          /* bật đèn 40 W lúc t0 */
    energy_meter_update(&m, 40.0, t0 + 1800);    /* 30 phút sau */

    CHECK(near(m.total_wh, 20.0));               /* 40 W * 0.5 h = 20 Wh */
    CHECK(near(m.cur.sec_on, 1800.0));
    CHECK(energy_stats(&m, "DAY", "2026-01-10", &hours, &kwh) == 0);
    CHECK(near(hours, 0.5));
    CHECK(near(kwh, 0.020));
    energy_meter_free(&m);
}

static void test_midnight_split(void)
{
    EnergyMeter m;
    time_t t0 = mk(2026, 1, 10, 23, 0);
    time_t t1 = mk(2026, 1, 11, 1, 0);
    double hours, kwh;

    energy_meter_init(&m, t0);
    energy_meter_update(&m, 40.0, t0);
    energy_meter_update(&m, 40.0, t1);           /* bật qua nửa đêm */

    /* mỗi ngày đúng 1 giờ, 40 Wh */
    CHECK(energy_stats(&m, "DAY", "2026-01-10", &hours, &kwh) == 0);
    CHECK(near(hours, 1.0));
    CHECK(near(kwh, 0.040));
    CHECK(energy_stats(&m, "DAY", "2026-01-11", &hours, &kwh) == 0);
    CHECK(near(hours, 1.0));
    CHECK(near(kwh, 0.040));
    /* tháng/năm cộng dồn 2 ngày */
    CHECK(energy_stats(&m, "MONTH", "2026-01", &hours, &kwh) == 0);
    CHECK(near(hours, 2.0));
    CHECK(near(kwh, 0.080));
    CHECK(energy_stats(&m, "YEAR", "2026", &hours, &kwh) == 0);
    CHECK(near(hours, 2.0));
    CHECK(near(kwh, 0.080));
    /* ngày khác không liên quan */
    CHECK(energy_stats(&m, "DAY", "2026-01-12", &hours, &kwh) == 0);
    CHECK(near(hours, 0.0) && near(kwh, 0.0));
    energy_meter_free(&m);
}

static void test_power_changes(void)
{
    EnergyMeter m;
    time_t t0 = mk(2026, 3, 5, 8, 0);
    double hours, kwh;

    energy_meter_init(&m, t0);
    energy_meter_update(&m, 0.0, t0);            /* tắt: không tính giờ */
    energy_meter_update(&m, 0.0, t0 + 3600);
    CHECK(near(m.total_sec_on, 0.0));
    CHECK(near(m.total_wh, 0.0));

    energy_meter_update(&m, 100.0, t0 + 3600);   /* bật 100 W */
    energy_meter_update(&m, 100.0, t0 + 7200);   /* 1 giờ -> 100 Wh */
    CHECK(energy_stats(&m, "DAY", "2026-03-05", &hours, &kwh) == 0);
    CHECK(near(hours, 1.0));
    CHECK(near(kwh, 0.100));

    /* đổi công suất: 200 W trong 30 phút -> thêm 100 Wh */
    energy_meter_update(&m, 200.0, t0 + 7200);
    energy_meter_update(&m, 200.0, t0 + 9000);
    CHECK(energy_stats(&m, "DAY", "2026-03-05", &hours, &kwh) == 0);
    CHECK(near(hours, 1.5));
    CHECK(near(kwh, 0.200));
    energy_meter_free(&m);
}

static void test_lazy_init_and_bad_args(void)
{
    EnergyMeter m;
    time_t t0 = mk(2026, 6, 1, 12, 0);
    double hours, kwh;

    memset(&m, 0, sizeof m);                     /* như Device memset 0 */
    energy_meter_update(&m, 40.0, t0);            /* ts<=0 -> init lười */
    CHECK(m.ts == t0);
    energy_meter_update(&m, 40.0, t0 - 100);      /* đồng hồ lùi: bỏ qua */
    CHECK(m.ts == t0);
    energy_meter_update(&m, 40.0, t0 + 3600);
    CHECK(near(m.total_wh, 40.0));

    CHECK(energy_stats(&m, "DAY", "2026-06-01", &hours, &kwh) == 0);
    CHECK(energy_stats(&m, "WEEK", "2026-06-01", &hours, &kwh) == -1);
    CHECK(energy_stats(&m, "DAY", "2026/06/01", &hours, &kwh) == -1);
    CHECK(energy_stats(&m, "DAY", "2026-6-1", &hours, &kwh) == -1);
    CHECK(energy_stats(&m, "MONTH", "2026-13", &hours, &kwh) == 0); /* chỉ kiểm định dạng */
    CHECK(energy_stats(NULL, "DAY", "2026-06-01", &hours, &kwh) == -1);
    energy_meter_free(&m);
}

int main(void)
{
    RUN(test_wh_30min);
    RUN(test_midnight_split);
    RUN(test_power_changes);
    RUN(test_lazy_init_and_bad_args);
    return TEST_DONE();
}
