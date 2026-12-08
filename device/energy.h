/* Đồng hồ điện + giờ hoạt động, tách theo ngày/tháng/năm (A12-A13).
 *
 * energy_meter_update() được gọi TRƯỚC mỗi lần đổi công suất:
 *   energy_meter_update(&d->meter, d->power_w, now);
 *   device_set(d, key, value);     // đổi power_w mới
 *   hw_light/fan/ac(d);
 *
 * Hàm tự tách khoảng thời gian chạy qua nửa đêm: bật 23:00-01:00 thì
 * mỗi ngày được tính 1 giờ. Lưu ý: tích luỹ theo giờ địa phương
 * (localtime/mktime) nên test phải dựng time_t bằng mktime. */
#ifndef ENERGY_H
#define ENERGY_H

#include <stddef.h>
#include <time.h>

typedef struct {
    char     date[11];    /* "YYYY-MM-DD" theo giờ địa phương */
    double   sec_on;      /* giây thiết bị bật (power_w > 0) trong ngày date */
    double   wh;          /* điện năng tích luỹ trong ngày date (Wh) */
} EnergyDay;

typedef struct {
    time_t    ts;          /* mốc cập nhật gần nhất */
    double    power_w;     /* công suất tại mốc ts (W) */
    EnergyDay cur;         /* ngày hiện tại */
    EnergyDay *days;       /* lịch sử các ngày trước cur.date */
    size_t    ndays;
    size_t    cap;
    double    total_wh;
    double    total_sec_on;
} EnergyMeter;

/* Khởi tạo tại mốc now (giờ địa phương). */
void energy_meter_init(EnergyMeter *m, time_t now);

/* Giải phóng days[]. */
void energy_meter_free(EnergyMeter *m);

/* Tích luỹ điện năng cho khoảng [m->ts, now) với công suất m->power_w,
 * rồi ghi nhận công suất mới = power_w tại now.
 * power_w == 0 nghĩa là thiết bị tắt -> chỉ trôi giờ, không tốn điện.
 * now < m->ts (đồng hồ lùi) bị bỏ qua; m->ts <= 0 (chưa init, ví dụ
 * Device memset 0 trong test) được khởi tạo lười tại now. */
void energy_meter_update(EnergyMeter *m, double power_w, time_t now);

/* Tổng giờ hoạt động + điện năng (kWh) cho period = "DAY"|"MONTH"|"YEAR"
 * và key tương ứng "YYYY-MM-DD"|"YYYY-MM"|"YYYY".
 * Trả 0 ok, -1 nếu tham số sai định dạng. */
int energy_stats(const EnergyMeter *m, const char *period,
                 const char *key, double *hours, double *kwh);

#endif
