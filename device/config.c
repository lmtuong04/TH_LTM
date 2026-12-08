#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONF_LINE_MAX 256

static int parse_type(const char *s, DeviceType *t)
{
    if (strcmp(s, "light") == 0)      { *t = DEV_LIGHT; return 0; }
    if (strcmp(s, "fan") == 0)        { *t = DEV_FAN;   return 0; }
    if (strcmp(s, "ac") == 0)         { *t = DEV_AC;    return 0; }
    return -1;
}

/* "5,6,13" hoặc "-" -> gpio[0..2], thiếu thì -1. */
static int parse_gpio(const char *s, int gpio[DEV_GPIO_MAX])
{
    int i;

    for (i = 0; i < DEV_GPIO_MAX; i++)
        gpio[i] = -1;
    if (strcmp(s, "-") == 0)
        return 0;

    {
        char buf[32];
        char *save = NULL, *tok;
        int n = 0;

        if (strlen(s) >= sizeof buf)
            return -1;
        strcpy(buf, s);
        for (tok = strtok_r(buf, ",", &save); tok;
             tok = strtok_r(NULL, ",", &save)) {
            char *end;
            long v;
            if (n >= DEV_GPIO_MAX)
                return -1;
            v = strtol(tok, &end, 10);
            if (end == tok || *end != '\0' || v < 0)
                return -1;
            gpio[n++] = (int)v;
        }
        return n > 0 ? 0 : -1;
    }
}

static int field_ok(const char *s, size_t cap)
{
    return s[0] != '\0' && strlen(s) < cap;
}

Device *config_load(const char *path, size_t *n_out)
{
    FILE *f;
    Device *devs = NULL;
    size_t n = 0, cap = 0;
    char line[CONF_LINE_MAX];

    if (n_out)
        *n_out = 0;
    f = fopen(path, "r");
    if (!f)
        return NULL;

    while (fgets(line, sizeof line, f)) {
        char *f_id, *f_type, *f_name, *f_pass, *f_gpio, *extra;
        Device d;
        Device *tmp;

        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0' || line[0] == '#')
            continue;

        memset(&d, 0, sizeof d);
        for (int i = 0; i < DEV_GPIO_MAX; i++)
            d.gpio[i] = -1;

        f_id   = strtok(line, " \t");
        f_type = strtok(NULL, " \t");
        f_name = strtok(NULL, " \t");
        f_pass = strtok(NULL, " \t");
        f_gpio = strtok(NULL, " \t");
        extra  = strtok(NULL, " \t");
        if (!f_id || !f_type || !f_name || !f_pass || !f_gpio || extra ||
            !field_ok(f_id, sizeof d.id) ||
            !field_ok(f_name, sizeof d.name) ||
            !field_ok(f_pass, sizeof d.password) ||
            parse_type(f_type, &d.type) != 0 ||
            parse_gpio(f_gpio, d.gpio) != 0) {
            fprintf(stderr, "config_load: dong sai dinh dang: %s\n", line);
            goto fail;
        }
        snprintf(d.id, sizeof d.id, "%s", f_id);
        snprintf(d.name, sizeof d.name, "%s", f_name);
        snprintf(d.password, sizeof d.password, "%s", f_pass);
        d.fan_speed = 1;
        d.ac_mode = AC_COOL;
        d.ac_temp = 26;

        if (n == cap) {
            cap = cap ? cap * 2 : 8;
            tmp = realloc(devs, cap * sizeof *devs);
            if (!tmp)
                goto fail;
            devs = tmp;
        }
        devs[n] = d;
        pthread_mutex_init(&devs[n].lock, NULL);
        energy_meter_init(&devs[n].meter, time(NULL));
        n++;
    }

    fclose(f);
    if (n_out)
        *n_out = n;
    return devs;

fail:
    fclose(f);
    free(devs);
    return NULL;
}

int config_save(const char *path, const DeviceList *list)
{
    char tmp[512];
    FILE *f;
    size_t i;
    int rc;

    if (!path || !list)
        return -1;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = fopen(tmp, "w");
    if (!f)
        return -1;

    for (i = 0; i < list->n; i++) {
        const Device *d = &list->items[i];
        char gpio[32] = "-";
        int g = 0;

        for (int j = 0; j < DEV_GPIO_MAX; j++) {
            if (d->gpio[j] < 0)
                break;
            g += snprintf(gpio + g, sizeof gpio - (size_t)g, "%s%d",
                          j ? "," : "", d->gpio[j]);
        }
        if (fprintf(f, "%s %s %s %s %s\n", d->id, device_type_name(d->type),
                    d->name, d->password, gpio) < 0) {
            fclose(f);
            remove(tmp);
            return -1;
        }
    }
    if (fclose(f) != 0) {
        remove(tmp);
        return -1;
    }
    rc = rename(tmp, path);
    if (rc != 0)
        remove(tmp);
    return rc;
}
