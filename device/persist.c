#include "persist.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

int persist_save(const char *path, const DeviceList *list)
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
        const EnergyMeter *m = &d->meter;
        if (fprintf(f, "%s %.6f %.3f %s %.6f %.3f\n",
                    d->id, m->total_wh, m->total_sec_on,
                    m->cur.date, m->cur.wh, m->cur.sec_on) < 0) {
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

static Device *find_by_id(DeviceList *list, const char *id)
{
    size_t i;
    for (i = 0; i < list->n; i++)
        if (strcmp(list->items[i].id, id) == 0)
            return &list->items[i];
    return NULL;
}

int persist_load(const char *path, DeviceList *list)
{
    FILE *f;
    char line[256];

    if (!path || !list)
        return -1;
    f = fopen(path, "r");
    if (!f)
        return 0;               /* chưa từng lưu: không phải lỗi */

    while (fgets(line, sizeof line, f)) {
        char id[DEV_ID_LEN], date[16];
        double twh, tsec, cwh, csec;
        Device *d;
        EnergyMeter *m;

        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0' || line[0] == '#')
            continue;
        if (sscanf(line, "%31s %lf %lf %10s %lf %lf", id, &twh, &tsec,
                   date, &cwh, &csec) != 6)
            continue;
        d = find_by_id(list, id);
        if (!d)
            continue;
        m = &d->meter;
        m->total_wh = twh;
        m->total_sec_on = tsec;
        m->cur.wh = cwh;
        m->cur.sec_on = csec;
        snprintf(m->cur.date, sizeof m->cur.date, "%.10s", date);
        /* đồng hồ tiếp tục từ bây giờ với công suất hiện tại */
        m->ts = time(NULL);
        m->power_w = (double)d->power_w;
    }
    fclose(f);
    return 0;
}
