/* Bản GPIO của lớp phần cứng: chạy trên Raspberry Pi với libgpiod (v2 API)
 * + PWM qua /sys/class/pwm cho quạt (A15).
 * Build: make HW=gpio   (cần libgpiod-dev; trên laptop/CI dùng bản console)
 *
 * Cách map chân (theo devices.conf, số BCM, gpiochip0):
 *   light : gpio[0]        -> LED đèn        (on = sáng)
 *   fan   : gpio[0]        -> chân PWM       (12/18 -> pwm0, 13/19 -> pwm1,
 *                                              duty theo hw_fan_duty_percent)
 *   ac    : gpio[0..2]     -> LED RGB R/G/B  (màu theo hw_ac_color)
 */
#include "hw.h"

#include <fcntl.h>
#include <gpiod.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "hw_map.h"
#include "lcd_i2c.h"

#define GPIO_CHIP    "/dev/gpiochip0"
#define PWM_CHIP     "/sys/class/pwm/pwmchip0"
#define PWM_PERIOD   "1000000"      /* ns -> 1 kHz */
#define MAX_HW_DEVS  64

typedef struct {
    const char *id;                     /* để đối chiếu khi hw_* được gọi */
    int         n_pins;
    int         pins[DEV_GPIO_MAX];     /* offset BCM trong chip */
    struct gpiod_line_request *req;     /* 1 request gom mọi chân của thiết bị */
} HwDev;

static struct gpiod_chip *g_chip;
static HwDev g_hw[MAX_HW_DEVS];
static int   g_n_hw;

/* Xin 1 request output cho các chân pins[0..n) của 1 chip, giá trị ban đầu 0. */
static struct gpiod_line_request *request_pins(const int *pins, int n)
{
    struct gpiod_line_settings *settings;
    struct gpiod_line_config *linecfg;
    struct gpiod_request_config *reqcfg;
    struct gpiod_line_request *req;
    int offsets[DEV_GPIO_MAX];
    int i;

    settings = gpiod_line_settings_new();
    linecfg = gpiod_line_config_new();
    reqcfg = gpiod_request_config_new();
    if (!settings || !linecfg || !reqcfg)
        goto fail;

    gpiod_line_settings_set_direction(settings, GPIOD_LINE_DIRECTION_OUTPUT);
    gpiod_line_settings_set_drive(settings, GPIOD_LINE_DRIVE_PUSH_PULL);
    gpiod_line_settings_set_bias(settings, GPIOD_LINE_BIAS_DISABLE);

    for (i = 0; i < n; i++) {
        gpiod_line_config_add_line_settings(linecfg, pins[i], settings);
        offsets[i] = pins[i];
    }
    gpiod_request_config_set_consumer(reqcfg, "device_sim");

    req = gpiod_chip_request_lines(g_chip, reqcfg, linecfg,
                                  (unsigned int)n, offsets);
    if (!req) {
        fprintf(stderr, "hw_gpio: request_lines that bai\n");
        goto fail;
    }
    for (i = 0; i < n; i++)
        gpiod_line_request_set_value(req, pins[i], GPIOD_LINE_VALUE_INACTIVE);

    gpiod_line_settings_free(settings);
    gpiod_line_config_free(linecfg);
    gpiod_request_config_free(reqcfg);
    return req;

fail:
    if (settings) gpiod_line_settings_free(settings);
    if (linecfg)  gpiod_line_config_free(linecfg);
    if (reqcfg)   gpiod_request_config_free(reqcfg);
    return NULL;
}

/* ---- PWM quạt qua sysfs (A15) ------------------------------------------- */

/* Số BCM -> kênh PWM của pwmchip0 (Pi 3/4). -1 nếu chân không phải PWM. */
static int pwm_channel_for_gpio(int gpio)
{
    if (gpio == 12 || gpio == 18)
        return 0;
    if (gpio == 13 || gpio == 19)
        return 1;
    return -1;
}

static int pwm_write(int ch, const char *attr, const char *val)
{
    char path[160];
    int fd, rc;

    snprintf(path, sizeof path, PWM_CHIP "/pwm%d/%s", ch, attr);
    fd = open(path, O_WRONLY);
    if (fd < 0)
        return -1;
    rc = (int)write(fd, val, strlen(val));
    close(fd);
    return rc < 0 ? -1 : 0;
}

static int pwm_ready[2];

/* Export + đặt period/enable 1 lần cho mỗi kênh. Trả 0 ok. */
static int pwm_ensure(int ch)
{
    char path[160], num[4];
    int fd;

    if (ch < 0 || ch > 1 || pwm_ready[ch])
        return ch >= 0 && ch <= 1 ? 0 : -1;

    snprintf(path, sizeof path, PWM_CHIP "/pwm%d", ch);
    if (access(path, F_OK) != 0) {
        snprintf(path, sizeof path, PWM_CHIP "/export");
        snprintf(num, sizeof num, "%d", ch);
        fd = open(path, O_WRONLY);
        if (fd < 0)
            return -1;
        if (write(fd, num, strlen(num)) < 0) {
            close(fd);
            return -1;
        }
        close(fd);
    }
    if (pwm_write(ch, "period", PWM_PERIOD) != 0 ||
        pwm_write(ch, "enable", "1") != 0)
        return -1;
    pwm_ready[ch] = 1;
    return 0;
}

static HwDev *find_hw(const char *id)
{
    int i;
    for (i = 0; i < g_n_hw; i++)
        if (strcmp(g_hw[i].id, id) == 0)
            return &g_hw[i];
    return NULL;
}

/* Đặt giá trị 1 chân; chân không thuộc thiết bị (index >= n_pins) bỏ qua. */
static void set_pin(HwDev *h, int idx, int value)
{
    if (h && idx < h->n_pins)
        gpiod_line_request_set_value(h->req, h->pins[idx],
                                     value ? GPIOD_LINE_VALUE_ACTIVE
                                           : GPIOD_LINE_VALUE_INACTIVE);
}

int hw_init(const DeviceList *list)
{
    size_t i;
    int j;

    if (g_chip)
        return 0;
    g_chip = gpiod_chip_open(GPIO_CHIP);
    if (!g_chip) {
        fprintf(stderr, "hw_gpio: khong mo duoc %s (can chay tren Pi?)\n",
                GPIO_CHIP);
        return -1;
    }

    g_n_hw = 0;
    lcd_init();                  /* B18: mở bus I2C cho LCD (no-op nếu không có) */
    if (list) {
        for (i = 0; i < list->n && g_n_hw < MAX_HW_DEVS; i++) {
            const Device *d = &list->items[i];
            HwDev *h;
            int pins[DEV_GPIO_MAX];
            int n = 0;

            /* quạt điều khiển qua PWM sysfs, không xin dòng GPIO */
            if (d->type == DEV_FAN)
                continue;

            for (j = 0; j < DEV_GPIO_MAX; j++)
                if (d->gpio[j] >= 0)
                    pins[n++] = d->gpio[j];
            if (n == 0)
                continue;

            h = &g_hw[g_n_hw];
            h->id = d->id;
            h->n_pins = n;
            memcpy(h->pins, pins, (size_t)n * sizeof pins[0]);
            h->req = request_pins(pins, n);
            if (h->req)
                g_n_hw++;
            else
                fprintf(stderr, "hw_gpio: bo qua %s (gpio %d,%d,%d)\n",
                        d->id, d->gpio[0], d->gpio[1], d->gpio[2]);
        }
    }
    return 0;
}

static void hw_apply(const Device *d, int pin0, int pin1, int pin2)
{
    HwDev *h = find_hw(d->id);
    if (!h)
        return;
    set_pin(h, 0, pin0);
    set_pin(h, 1, pin1);
    set_pin(h, 2, pin2);
}

void hw_light(const Device *d)
{
    hw_apply(d, d->on, 0, 0);
}

void hw_fan(const Device *d)
{
    int ch = d->gpio[0] >= 0 ? pwm_channel_for_gpio(d->gpio[0]) : -1;
    int pct = hw_fan_duty_percent(d->on, d->fan_speed);
    char duty[16];

    if (ch < 0 || pwm_ensure(ch) != 0) {
        fprintf(stderr, "hw_gpio: %s khong co PWM (gpio %d)\n",
                d->id, d->gpio[0]);
        return;
    }
    /* period = 1000000 ns -> duty_cycle = pct * 10000 ns */
    snprintf(duty, sizeof duty, "%d", pct * 10000);
    pwm_write(ch, "duty_cycle", duty);
}

void hw_ac(const Device *d)
{
    /* gpio[0..2] = LED RGB R/G/B, màu theo chế độ (hw_ac_color) */
    HwDev *h = find_hw(d->id);
    int rgb[3];

    hw_ac_color(d->on, d->ac_mode, rgb);
    lcd_show_ac(d);              /* B18: LCD I2C hiện mode + nhiệt độ */
    if (!h)
        return;
    set_pin(h, 0, rgb[0]);
    set_pin(h, 1, rgb[1]);
    set_pin(h, 2, rgb[2]);
}

void hw_set_output(FILE *out)
{
    (void)out;  /* bản gpio không in bảng trạng thái */
}

void hw_close(void)
{
    int i;
    for (i = 0; i < g_n_hw; i++) {
        if (g_hw[i].req) {
            gpiod_line_request_release(g_hw[i].req);
            g_hw[i].req = NULL;
        }
        g_hw[i].id = NULL;
    }
    g_n_hw = 0;
    if (g_chip) {
        gpiod_chip_close(g_chip);
        g_chip = NULL;
    }
    lcd_close();
}
