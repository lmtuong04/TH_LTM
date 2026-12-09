/* Lưu/đọc số liệu điện năng khi device_sim thoát (A17).
 * File text, mỗi dòng 1 thiết bị:
 *   <id> <total_wh> <total_sec_on> <cur_date> <cur_wh> <cur_sec_on>
 * Lịch sử các ngày trước cur không lưu (STATS ngày cũ sẽ về 0 sau
 * khi khởi động lại — chấp nhận được cho đồ án). */
#ifndef PERSIST_H
#define PERSIST_H

#include "device.h"

/* Ghi số liệu của mọi thiết bị ra path. 0 ok, -1 lỗi. */
int persist_save(const char *path, const DeviceList *list);

/* Đọc lại số liệu vào list (gọi sau config_load). Thiết bị không có
 * trong file giữ số liệu 0. Trả 0 ok (kể cả file không tồn tại),
 * -1 nếu file tồn tại nhưng lỗi đọc. */
int persist_load(const char *path, DeviceList *list);

#endif
