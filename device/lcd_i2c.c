/* LCD 16x2 HD44780 qua I2C PCF8574 (B18).
 *
 * Bus: /dev/i2c-1, địa chỉ slave mặc định 0x27 (có thể đổi bằng
 * LCD_I2C_ADDR khi build: make HW=gpio EXTRA_CFLAGS=-DLCD_I2C_ADDR=0x3f).
 *
 * Giao thức PCF8574: 1 byte = P7..P0; bit3=EN, bit2=RW, bit1=RS,
 * bit0=backlight. LCD chạy chế độ 4-bit (D4-D7 trên P4-P7).
 *
 * lcd_init() thất bại êm (trả -1) nếu không có /dev/i2c-1 -> các hàm
 * lcd_* khác chỉ no-op, device_sim không crash trên máy không có LCD. */
#include "lcd_i2c.h"

#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#ifndef LCD_I2C_BUS
#define LCD_I2C_BUS  "/dev/i2c-1"
#endif
#ifndef LCD_I2C_ADDR
#define LCD_I2C_ADDR 0x27
#endif

#define PIN_RS 0x01
#define PIN_RW 0x02
#define PIN_EN 0x04
#define PIN_BL 0x08

/* HD44780 commands (chế độ 4-bit) */
#define LCD_CLEARDISP   0x01
#define LCD_RETURNHOME 0x02
#define LCD_ENTRYLEFT  0x06
#define LCD_DISPLAYON  0x0C
#define LCD_4BIT_2LINE 0x28
#define LCD_SETDDRAM   0x80

static int g_fd = -1;
static int g_col;

static int lcd_write_byte(unsigned char data)
{
    if (g_fd < 0)
        return -1;
    return write(g_fd, &data, 1) == 1 ? 0 : -1;
}

/* Gửi nibble: byte PCF8574 gồm control bits + 4 bit data. */
static void lcd_nibble(unsigned char ctrl, unsigned char nib)
{
    unsigned char b = ctrl | PIN_BL | (nib & 0x0F);
    lcd_write_byte(b);
    lcd_write_byte(b | PIN_EN);      /* xung EN lên */
    lcd_write_byte(b);               /* EN xuống */
    usleep(50);
}

/* Gửi 1 byte lệnh/dữ liệu (2 nibble high trước). */
static void lcd_byte(unsigned char ctrl, unsigned char val)
{
    lcd_nibble(ctrl, val >> 4);
    lcd_nibble(ctrl, val & 0x0F);
    usleep(50);
}

static void lcd_command(unsigned char cmd)
{
    lcd_byte(0, cmd);
    if (cmd == LCD_CLEARDISP || cmd == LCD_RETURNHOME)
        usleep(2000);
}

static void lcd_data(unsigned char ch)
{
    lcd_byte(PIN_RS, ch);
}

int lcd_init(void)
{
    if (g_fd >= 0)
        return 0;
    g_fd = open(LCD_I2C_BUS, O_RDWR);
    if (g_fd < 0)
        return -1;
    if (ioctl(g_fd, I2C_SLAVE, LCD_I2C_ADDR) < 0) {
        close(g_fd);
        g_fd = -1;
        return -1;
    }
    /* HD44780 init sequence (4-bit): 3x 0x30 -> 0x20 (chuyển 4-bit) -> 0x28 */
    lcd_nibble(0, 0x03);
    usleep(4500);
    lcd_nibble(0, 0x03);
    usleep(4500);
    lcd_nibble(0, 0x03);
    usleep(150);
    lcd_nibble(0, 0x02);
    usleep(150);
    lcd_command(LCD_4BIT_2LINE);
    lcd_command(LCD_DISPLAYON);
    lcd_command(LCD_CLEARDISP);
    lcd_command(LCD_ENTRYLEFT);
    g_col = 0;
    return 0;
}

/* Hiện chuỗi tại vị trí (col,row); cắt bớt cho vừa 16 ký tự/dòng. */
static void lcd_puts(int row, const char *s)
{
    int col = 0;
    char buf[17];

    if (g_fd < 0 || !s)
        return;
    snprintf(buf, sizeof buf, "%s", s);
    lcd_command(LCD_RETURNHOME);
    if (row == 1)
        lcd_command(LCD_SETDDRAM | 0x40);
    for (col = 0; buf[col] && col < 16; col++)
        lcd_data((unsigned char)buf[col]);
    g_col = col;
}

void lcd_show_ac(const Device *d)
{
    char line[32];
    const char *mode;

    if (g_fd < 0 || !d)
        return;
    if (!d->on) {
        lcd_puts(0, "AC: OFF");
        lcd_puts(1, "");
        return;
    }
    mode = ac_mode_name(d->ac_mode);   /* "cool" | "heat" | "dry" */
    snprintf(line, sizeof line, "%s %dC", mode, d->ac_temp);
    lcd_puts(0, line);
    lcd_puts(1, "SmartHome");
}

void lcd_close(void)
{
    if (g_fd >= 0) {
        lcd_command(LCD_CLEARDISP);
        close(g_fd);
        g_fd = -1;
    }
}
