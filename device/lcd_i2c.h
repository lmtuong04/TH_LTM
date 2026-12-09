/* LCD 16x2 HD44780 gắn qua module I2C PCF8574 (backpack), địa chỉ
 * thường gặp 0x27 trên bus /dev/i2c-1 của Raspberry Pi.
 *
 * Chỉ build khi HW=gpio; bản console/laptop không đụng tới file này.
 * Mọi hàm đều "im lặng" nếu không mở được bus (máy không có LCD)
 * -> device_sim vẫn chạy bình thường, chỉ không hiện LCD. */
#ifndef LCD_I2C_H
#define LCD_I2C_H

#include "device.h"

/* Mở /dev/i2c-1 + ioctl(I2C_SLAVE). Trả 0 ok, -1 nếu không có bus.
 * Gọi 1 lần từ hw_init(). */
int  lcd_init(void);

/* Hiện trạng thái điều hòa: dòng 1 = mode/nhiệt độ, dòng 2 = nhãn.
 * vd: "cool 24C" / "AC: OFF" khi tắt. An toàn gọi kể cả khi
 * lcd_init thất bại. */
void lcd_show_ac(const Device *d);

void lcd_close(void);

#endif
