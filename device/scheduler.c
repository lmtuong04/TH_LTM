#include "scheduler.h"

#include <stdio.h>
#include <string.h>

#include "hw.h"

/* Chu kỳ ngủ tối đa giữa 2 lần kiểm tra (đề phòng lỡ đánh thức). */
#define TICK_MS 500

static void apply_power(Device *d, int on)
{
    energy_meter_update(&d->meter, (double)d->power_w, time(NULL));
    device_set(d, "power", on ? "on" : "off");
    switch (d->type) {
    case DEV_LIGHT: hw_light(d); break;
    case DEV_FAN:   hw_fan(d);   break;
    case DEV_AC:    hw_ac(d);    break;
    default:        break;
    }
}

int scheduler_tick(DeviceList *list, time_t now)
{
    int fired = 0;
    size_t i;

    if (!list)
        return 0;
    for (i = 0; i < list->n; i++) {
        Device *d = &list->items[i];
        int action;

        pthread_mutex_lock(&d->lock);
        if (d->timer_at == 0 || now < d->timer_at) {
            pthread_mutex_unlock(&d->lock);
            continue;
        }
        action = d->timer_action;
        d->timer_at = 0;
        d->timer_action = 0;
        /* áp dụng trong cùng critical section như cmd_set để tránh race */
        apply_power(d, action == 1);
        pthread_mutex_unlock(&d->lock);
        fired++;
    }
    return fired;
}

/* Hạn gần nhất trong list (0 = không có timer). */
static time_t next_deadline(DeviceList *list)
{
    time_t best = 0;
    size_t i;

    for (i = 0; i < list->n; i++) {
        Device *d = &list->items[i];
        pthread_mutex_lock(&d->lock);
        if (d->timer_at && (!best || d->timer_at < best))
            best = d->timer_at;
        pthread_mutex_unlock(&d->lock);
    }
    return best;
}

static void *scheduler_main(void *arg)
{
    Scheduler *s = arg;

    while (s->running) {
        struct timespec ts;
        time_t now = time(NULL);
        time_t dl = next_deadline(s->list);
        long wait_ms = TICK_MS;

        scheduler_tick(s->list, now);
        if (dl && dl > now) {
            long dms = (dl - now) * 1000;
            if (dms < wait_ms)
                wait_ms = dms;
        }

        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += wait_ms * 1000000L;
        ts.tv_sec  += ts.tv_nsec / 1000000000L;
        ts.tv_nsec %= 1000000000L;

        pthread_mutex_lock(&s->lock);
        pthread_cond_timedwait(&s->cv, &s->lock, &ts);
        pthread_mutex_unlock(&s->lock);
    }
    return NULL;
}

int scheduler_start(Scheduler *s, DeviceList *list)
{
    memset(s, 0, sizeof *s);
    s->list = list;
    s->running = 1;
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->cv, NULL);
    if (pthread_create(&s->thread, NULL, scheduler_main, s) != 0) {
        s->running = 0;
        pthread_mutex_destroy(&s->lock);
        pthread_cond_destroy(&s->cv);
        return -1;
    }
    return 0;
}

void scheduler_wake(Scheduler *s)
{
    if (!s)
        return;
    pthread_mutex_lock(&s->lock);
    pthread_cond_signal(&s->cv);
    pthread_mutex_unlock(&s->lock);
}

void scheduler_stop(Scheduler *s)
{
    if (!s || !s->running)
        return;
    s->running = 0;
    scheduler_wake(s);
    pthread_join(s->thread, NULL);
    pthread_mutex_destroy(&s->lock);
    pthread_cond_destroy(&s->cv);
}
