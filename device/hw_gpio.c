/* Bản GPIO của lớp phần cứng: chạy trên Raspberry Pi với libgpiod (v2 API).
 * Build: make HW=gpio   (cần libgpiod-dev; trên laptop/CI dùng bản console)
 *
 * Cách map chân (theo devices.conf, số BCM, gpiochip0):
 *   light : gpio[0]        -> LED đèn        (on = sáng)
 *   fan   : gpio[0]        -> LED/PWM quạt   (on = chạy; PWM tinh chỉnh ở A13)
 *   ac    : gpio[0..2]     -> LED cool/heat/dry (bật đúng mode khi on)
 */
#include "hw.h"

#include <gpiod.h>
#include <stdio.h>
#include <string.h>

#define GPIO_CHIP   "/dev/gpiochip0"
#define MAX_HW_DEVS 64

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
    if (list) {
        for (i = 0; i < list->n && g_n_hw < MAX_HW_DEVS; i++) {
            const Device *d = &list->items[i];
            HwDev *h;
            int pins[DEV_GPIO_MAX];
            int n = 0;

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
    /* TODO A13: PWM theo fan_speed thay cho bật/tắt */
    hw_apply(d, d->on, 0, 0);
}

void hw_ac(const Device *d)
{
    /* gpio[0]=cool, gpio[1]=heat, gpio[2]=dry: sáng đúng mode khi on */
    hw_apply(d,
             d->on && d->ac_mode == AC_COOL,
             d->on && d->ac_mode == AC_HEAT,
             d->on && d->ac_mode == AC_DRY);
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
}
