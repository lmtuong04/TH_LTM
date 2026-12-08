#include "energy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_date(EnergyDay *d, time_t t)
{
    struct tm tm;
    char buf[32];

    localtime_r(&t, &tm);
    snprintf(buf, sizeof buf, "%04d-%02d-%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    memcpy(d->date, buf, sizeof d->date);
}

/* 0:00 ngày kế tiếp tính từ ngày chứa t (giờ địa phương). */
static time_t next_midnight(time_t t)
{
    struct tm tm;

    localtime_r(&t, &tm);
    tm.tm_hour = 0;
    tm.tm_min = 0;
    tm.tm_sec = 0;
    tm.tm_mday += 1;
    return mktime(&tm);
}

static void accumulate(EnergyMeter *m, double w, double dt)
{
    double wh = w * dt / 3600.0;

    if (dt <= 0.0)
        return;
    m->cur.wh += wh;
    m->total_wh += wh;
    if (w > 0.0) {
        m->cur.sec_on += dt;
        m->total_sec_on += dt;
    }
}

/* Lưu ngày hiện tại vào lịch sử (nếu có số liệu) rồi mở ngày mới. */
static void rollover(EnergyMeter *m, time_t now)
{
    if (m->cur.sec_on > 0.0 || m->cur.wh > 0.0) {
        if (m->ndays == m->cap) {
            size_t ncap = m->cap ? m->cap * 2 : 16;
            EnergyDay *tmp = realloc(m->days, ncap * sizeof *tmp);
            if (tmp) {
                m->days = tmp;
                m->cap = ncap;
            }
        }
        if (m->ndays < m->cap)      /* hết RAM: bỏ ngày, tổng vẫn đúng */
            m->days[m->ndays++] = m->cur;
    }
    memset(&m->cur, 0, sizeof m->cur);
    set_date(&m->cur, now);
}

void energy_meter_init(EnergyMeter *m, time_t now)
{
    memset(m, 0, sizeof *m);
    set_date(&m->cur, now);
    m->ts = now;
}

void energy_meter_free(EnergyMeter *m)
{
    free(m->days);
    m->days = NULL;
    m->ndays = m->cap = 0;
}

void energy_meter_update(EnergyMeter *m, double power_w, time_t now)
{
    time_t end;

    if (m->ts <= 0) {               /* chưa init -> khởi tạo lười */
        energy_meter_init(m, now);
        m->power_w = power_w;
        return;
    }
    if (now < m->ts)
        now = m->ts;                /* đồng hồ lùi: bỏ qua */

    for (;;) {
        end = next_midnight(m->ts);
        if (now <= end)
            break;
        accumulate(m, m->power_w, difftime(end, m->ts));
        rollover(m, end);
        m->ts = end;
    }
    accumulate(m, m->power_w, difftime(now, m->ts));
    m->ts = now;
    m->power_w = power_w;
}

static int key_ok(const char *key, size_t len)
{
    size_t i;

    if (strlen(key) != len)
        return 0;
    for (i = 0; i < len; i++) {
        char ch = key[i];
        if (i == 4 || i == 7) {
            if (ch != '-')
                return 0;
        } else if (ch < '0' || ch > '9') {
            return 0;
        }
    }
    return 1;
}

static void add_day(double *sec, double *wh, const EnergyDay *d,
                    const char *key, size_t klen)
{
    if (strncmp(d->date, key, klen) == 0) {
        *sec += d->sec_on;
        *wh  += d->wh;
    }
}

int energy_stats(const EnergyMeter *m, const char *period,
                 const char *key, double *hours, double *kwh)
{
    size_t klen, i;
    double sec = 0.0, wh = 0.0;

    if (!m || !period || !key || !hours || !kwh)
        return -1;
    if (strcmp(period, "DAY") == 0)
        klen = 10;                  /* YYYY-MM-DD */
    else if (strcmp(period, "MONTH") == 0)
        klen = 7;                   /* YYYY-MM */
    else if (strcmp(period, "YEAR") == 0)
        klen = 4;                   /* YYYY */
    else
        return -1;
    if (!key_ok(key, klen))
        return -1;

    for (i = 0; i < m->ndays; i++)
        add_day(&sec, &wh, &m->days[i], key, klen);
    add_day(&sec, &wh, &m->cur, key, klen);

    *hours = sec / 3600.0;
    *kwh   = wh / 1000.0;
    return 0;
}
