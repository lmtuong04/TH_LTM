/* Đọc/ghi devices.conf: mỗi dòng "id  type  name  password  gpio1,gpio2,..."
 * (gpio cách nhau dấu phẩy, "-" nếu không có; dòng trống và '#' bị bỏ qua).
 * Ghi file theo kiểu nguyên tử: ghi file tạm rồi rename(). */
#ifndef CONFIG_H
#define CONFIG_H

#include "device.h"

/* Đọc cấu hình, trả mảng Device malloc'd (caller tự free).
 * *n_out nhận số thiết bị. Trả NULL nếu lỗi (file thiếu/sai định dạng/hết
 * bộ nhớ). */
Device *config_load(const char *path, size_t *n_out);

/* Ghi danh sách ra path qua file tạm + rename(). 0 ok, -1 lỗi. */
int config_save(const char *path, const DeviceList *list);

#endif
