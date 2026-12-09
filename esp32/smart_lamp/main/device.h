/* Trang thai thiet bi + token + timer + nang luong (don gian hoa cho ESP32).
 * Chi 1 thiet bi: den o GPIO26, 40 W. */
#ifndef DEVICE_H
#define DEVICE_H

#include <stddef.h>
#include <time.h>

#define DEV_ID        "ESP32-01"
#define DEV_NAME      "Den_ESP32"     /* khong dau cach: DEVICE reply 5 truong */
#define DEV_TYPE      "light"
#define DEV_PASSWD    "1234"          /* doi bang PASSWD tu app */
#define DEV_POWER_W   40
#define AUTH_MAX      8
#define AUTH_TOKEN_LEN 32
#define AUTH_APP_ID_LEN 33
#define AUTH_TOKEN_TTL 3600

/* Goi khi trang thai on/off thay doi -> lat GPIO. */
void device_hw_set(int on);

void device_init(void);

/* Xu ly 1 dong lenh TCP (da bo '\n'). Tra 1: client tiep tuc;
 * 0: ngat ket noi (QUIT). Tu gui reply qua fd. */
int device_handle_command(int fd, char *line);

/* Goi dinh ky ~200ms: ap timer + tich luy nang luong. */
void device_tick(void);

/* Tra 1 neu dang BAT. */
int device_is_on(void);

/* Bat/tat truc tiep (webserver dung). */
void device_set_on(int on);

#endif
