/* Đo tải (A18): N client đồng thời, mỗi client CONNECT 1 lần rồi gửi
 * n lệnh SET luân phiên power on/off. Đo độ trễ từng lệnh bằng
 * clock_gettime(CLOCK_MONOTONIC), in thông lượng + p50/p95/p99 + % lỗi.
 *
 * Cách dùng:
 *   ./loadtest [-h host] [-p port] [-d DEVICE] [-a app_id] [-k password]
 *              [-c clients] [-n commands] [-t timeout_ms]
 * Mặc định: 127.0.0.1:50001 LIGHT-01 app "loadtest" pass "1234",
 *           10 client x 100 lệnh, timeout 3000 ms.
 * Nhiều client: ulimit -n 4096 trước (mỗi client giữ 1 socket). */
#include "auth.h"
#include "client.h"
#include "protocol.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    const char *host;
    int         port;
    const char *id;
    const char *app_id;
    const char *password;
    int         ncmds;
    int         timeout_ms;
    int         index;          /* client thứ mấy -> offset vào mảng lat */
    double     *lat;            /* ncmds phần tử */
    int        *errors;         /* +1 mỗi lệnh lỗi */
} WorkerArg;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void *worker_main(void *arg)
{
    WorkerArg *w = arg;
    char service[8], cmd[PROTO_MAX_LINE], reply[PROTO_MAX_LINE];
    char token[AUTH_TOKEN_LEN + 1];
    int fd, i, on = 0;

    snprintf(service, sizeof service, "%d", w->port);
    fd = client_connect(w->host, service, w->timeout_ms);
    if (fd < 0) {
        *w->errors = w->ncmds;      /* không kết nối được: tính hết là lỗi */
        return NULL;
    }

    /* CONNECT một lần, giữ token cho mọi lệnh sau */
    snprintf(cmd, sizeof cmd, "CONNECT %s %s %s", w->id, w->app_id,
             w->password);
    if (client_send(fd, cmd) != 0 ||
        client_recv(fd, reply, sizeof reply) != 1 ||
        sscanf(reply, "200 %32s", token) != 1) {
        *w->errors = w->ncmds;
        client_close(fd);
        return NULL;
    }

    for (i = 0; i < w->ncmds; i++) {
        double t0, dt;
        on = !on;
        snprintf(cmd, sizeof cmd, "SET %s %s %s power %s",
                 w->id, w->app_id, token, on ? "on" : "off");
        t0 = now_ms();
        if (client_send(fd, cmd) != 0 ||
            client_recv(fd, reply, sizeof reply) != 1 ||
            strncmp(reply, "200 ", 4) != 0) {
            (*w->errors)++;
            /* kết nối chết: đóng, mở lại cho các lệnh sau (không retry) */
            client_close(fd);
            fd = client_connect(w->host, service, w->timeout_ms);
            if (fd < 0) {
                *w->errors += w->ncmds - i - 1;
                break;
            }
            snprintf(cmd, sizeof cmd, "CONNECT %s %s %s", w->id,
                     w->app_id, w->password);
            if (client_send(fd, cmd) != 0 ||
                client_recv(fd, reply, sizeof reply) != 1 ||
                sscanf(reply, "200 %32s", token) != 1) {
                *w->errors += w->ncmds - i - 1;
                client_close(fd);
                break;
            }
            continue;
        }
        dt = now_ms() - t0;
        w->lat[i] = dt;
    }
    client_close(fd);
    return NULL;
}

int main(int argc, char **argv)
{
    const char *host = "127.0.0.1";
    int port = PROTO_TCP_PORT;
    const char *id = "LIGHT-01";
    const char *app_id = "loadtest";
    const char *password = "1234";
    int clients = 10, ncmds = 100, timeout_ms = 3000;
    int i;
    double t_start, t_end, wall, ops_per_sec, err_pct;
    long total_ops = 0, total_err = 0;
    double *lat, *sorted;
    pthread_t *tids;
    WorkerArg *args;
    int *errs;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) break;
        if (!strcmp(a, "-h")) host = v;
        else if (!strcmp(a, "-p")) port = atoi(v);
        else if (!strcmp(a, "-d")) id = v;
        else if (!strcmp(a, "-a")) app_id = v;
        else if (!strcmp(a, "-k")) password = v;
        else if (!strcmp(a, "-c")) clients = atoi(v);
        else if (!strcmp(a, "-n")) ncmds = atoi(v);
        else if (!strcmp(a, "-t")) timeout_ms = atoi(v);
        else {
            fprintf(stderr, "loadtest: tham so la: %s\n", a);
            return 2;
        }
        i++;
    }
    if (clients < 1 || ncmds < 1 || port <= 0 || port > 65535) {
        fprintf(stderr, "loadtest: tham so khong hop le\n");
        return 2;
    }

    lat    = calloc((size_t)clients * ncmds, sizeof *lat);
    sorted = malloc((size_t)clients * ncmds * sizeof *sorted);
    errs   = calloc((size_t)clients, sizeof *errs);
    tids   = malloc((size_t)clients * sizeof *tids);
    args   = calloc((size_t)clients, sizeof *args);
    if (!lat || !sorted || !errs || !tids || !args) {
        fprintf(stderr, "loadtest: het bo nho\n");
        return 1;
    }
    for (i = 0; i < clients; i++) {
        args[i].host = host;
        args[i].port = port;
        args[i].id = id;
        args[i].app_id = app_id;
        args[i].password = password;
        args[i].ncmds = ncmds;
        args[i].timeout_ms = timeout_ms;
        args[i].index = i;
        args[i].lat = lat + (size_t)i * ncmds;
        args[i].errors = &errs[i];
    }

    fprintf(stderr, "loadtest: %d client x %d lenh SET toi %s:%d (%s)\n",
            clients, ncmds, host, port, id);
    t_start = now_ms();
    for (i = 0; i < clients; i++)
        pthread_create(&tids[i], NULL, worker_main, &args[i]);
    for (i = 0; i < clients; i++)
        pthread_join(tids[i], NULL);
    t_end = now_ms();

    wall = (t_end - t_start) / 1000.0;
    total_ops = (long)clients * ncmds;
    for (i = 0; i < clients; i++)
        total_err += errs[i];

    /* gom độ trễ của các lệnh THÀNH CÔNG (lat[] mặc định 0 cho lệnh
     * lỗi -> phải loại: đánh dấu lat<0 cho lỗi thay vì bỏ sót) */
    {
        size_t nlat = 0, j;
        for (j = 0; j < (size_t)total_ops; j++)
            if (lat[j] > 0.0)
                sorted[nlat++] = lat[j];
        ops_per_sec = wall > 0 ? (double)total_ops / wall : 0.0;
        err_pct = total_ops ? 100.0 * total_err / total_ops : 0.0;

        printf("clients:      %d\n", clients);
        printf("commands:     %d (SET power on/off)\n", ncmds);
        printf("total_ops:    %ld\n", total_ops);
        printf("wall_time:    %.3f s\n", wall);
        printf("ops/sec:      %.1f\n", ops_per_sec);
        printf("errors:       %ld (%.2f%%)\n", total_err, err_pct);
        if (nlat > 0) {
            double p50, p95, p99;
            qsort(sorted, nlat, sizeof *sorted, cmp_double);
            p50 = sorted[(size_t)(nlat * 0.50)];
            p95 = sorted[(size_t)(nlat * 0.95)];
            p99 = sorted[(size_t)(nlat * 0.99)];
            printf("latency ms:   p50=%.2f p95=%.2f p99=%.2f (n=%zu)\n",
                   p50, p95, p99, nlat);
        }
    }

    free(lat);
    free(sorted);
    free(errs);
    free(tids);
    free(args);
    return total_err == total_ops && total_ops > 0 ? 1 : 0;
}
