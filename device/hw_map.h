/* Hàm thuần ánh xạ trạng thái thiết bị -> phần cứng (A15).
 * Không đụng GPIO/sysfs nên test được trên mọi máy; hw_gpio.c gọi
 * các hàm này rồi mới ghi phần cứng. */
#ifndef HW_MAP_H
#define HW_MAP_H

#include "device.h"

/* % PWM cho quạt theo PLAN_2: tắt=0, số 1/2/3 -> 40/70/100.
 * speed ngoài 1..3 quy về mức gần nhất (như device_compute_power). */
int hw_fan_duty_percent(int on, int speed);

/* Màu RGB (mỗi phần tử 0 hoặc 1, index 0=R 1=G 2=B) cho LED RGB
 * mô phỏng điều hòa: tắt=000, mát=xanh lam(001), nóng=đỏ(100),
 * hút ẩm=xanh lục(010). */
void hw_ac_color(int on, AcMode mode, int rgb[3]);

#endif
