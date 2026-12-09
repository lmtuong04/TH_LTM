/* Bộ hẹn giờ (A16): 1 luồng riêng quét timer_at của từng Device và áp
 * dụng "power on|off" khi tới giờ. Dùng pthread_cond_timedwait để ngủ
 * tới đúng hạn gần nhất thay vì quay vòng.
 *
 * scheduler_tick() được tách riêng để test không cần luồng: truyền
 * now giả lập rồi kiểm tra trạng thái thiết bị. */
#ifndef SCHEDULER_H
#define SCHEDULER_H

#include <pthread.h>
#include <time.h>

#include "device.h"

typedef struct {
    DeviceList       *list;
    pthread_t         thread;
    pthread_mutex_t   lock;      /* bảo vệ hàng đợi đánh thức */
    pthread_cond_t    cv;
    volatile int      running;
} Scheduler;

/* Mở luồng scheduler cho list. 0 ok, -1 lỗi. */
int  scheduler_start(Scheduler *s, DeviceList *list);
void scheduler_stop(Scheduler *s);

/* Đánh thức luồng ngay (gọi sau khi đặt/hủy TIMER) để không phải chờ
 * hết chu kỳ ngủ. */
void scheduler_wake(Scheduler *s);

/* Quét toàn bộ thiết bị, áp dụng timer đã tới hạn tại thời điểm now.
 * Trả số timer đã chạy. Hàm này tự lock từng Device. */
int scheduler_tick(DeviceList *list, time_t now);

#endif
