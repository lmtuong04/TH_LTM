#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "hw.h"
#include "protocol.h"

int udp_open(int port)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    int one = 1;
    struct timeval tv = { .tv_sec = 0, .tv_usec = 200 * 1000 };
    struct sockaddr_in addr;

    if (fd < 0)
        return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

void udp_handle_datagram(int sock, const DeviceList *list,
                         char *buf, ssize_t len,
                         const struct sockaddr *from, socklen_t fromlen)
{
    char line[PROTO_MAX_LINE];
    char *argv[PROTO_MAX_ARGS];
    int argc, i;

    if (len <= 0 || !list)
        return;
    if ((size_t)len >= sizeof line)
        len = (ssize_t)sizeof line - 1;
    memcpy(line, buf, (size_t)len);
    line[len] = '\0';
    if (len > 0 && line[len - 1] == '\n')
        line[--len] = '\0';
    if (len > 0 && line[len - 1] == '\r')
        line[--len] = '\0';

    argc = proto_split(line, argv, PROTO_MAX_ARGS);
    if (argc < 1 || strcmp(argv[0], "SCAN") != 0)
        return;
    /* SCAN <app_id>: app_id không cần cho discovery, bỏ qua */

    for (i = 0; i < (int)list->n; i++) {
        const Device *d = &list->items[i];
        char msg[192];
        int m = snprintf(msg, sizeof msg, "DEVICE %s %s %d %s\n",
                         d->id, device_type_name(d->type),
                         PROTO_TCP_PORT, d->name);
        if (m > 0)
            sendto(sock, msg, (size_t)m, 0, from, fromlen);
    }
}

void udp_serve_loop(int sock, const DeviceList *list, volatile int *stop)
{
    char buf[PROTO_MAX_LINE];

    for (;;) {
        struct sockaddr_storage from;
        socklen_t fromlen = sizeof from;
        ssize_t len;

        len = recvfrom(sock, buf, sizeof buf, 0,
                       (struct sockaddr *)&from, &fromlen);
        if (len < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (stop && !*stop)
                    break;
                continue;
            }
            break;
        }
        if (stop && !*stop)
            break;
        udp_handle_datagram(sock, list, buf, len,
                            (struct sockaddr *)&from, fromlen);
    }
}

static void *udp_thread_main(void *arg)
{
    UdpServer *srv = arg;
    udp_serve_loop(srv->fd, srv->list, &srv->running);
    return NULL;
}

int udp_server_start(UdpServer *srv, const DeviceList *list, int port)
{
    memset(srv, 0, sizeof *srv);
    srv->fd = udp_open(port);
    if (srv->fd < 0)
        return -1;
    srv->list = list;
    srv->running = 1;
    if (pthread_create(&srv->thread, NULL, udp_thread_main, srv) != 0) {
        close(srv->fd);
        srv->fd = -1;
        srv->running = 0;
        return -1;
    }
    return 0;
}

void udp_server_stop(UdpServer *srv)
{
    if (!srv || srv->fd < 0)
        return;
    srv->running = 0;
    pthread_join(srv->thread, NULL);
    close(srv->fd);
    srv->fd = -1;
}

/* ---- TCP ---------------------------------------------------------------- */

int tcp_open(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    struct sockaddr_in addr;

    if (fd < 0)
        return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);

    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
        listen(fd, 128) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int reply(int fd, int code)
{
    return send_line(fd, "%d %s", code, proto_status_text(code)) == 0;
}

static Device *find_device(const DeviceList *list, const char *id)
{
    size_t i;

    if (!list)
        return NULL;
    for (i = 0; i < list->n; i++)
        if (strcmp(list->items[i].id, id) == 0)
            return &list->items[i];
    return NULL;
}

/* CONNECT <device_id> <app_id> <password> -> 200 <token> | 401 | 404 | 422 | 429
 * A17: sai mật khẩu 5 lần -> khoá thiết bị 5 phút (429 LOCKED). */
static int cmd_connect(TcpClient *c, char **argv)
{
    Device *d;
    char token[AUTH_TOKEN_LEN + 1];
    time_t now = time(NULL);
    int locked = 0;

    d = find_device(c->list, argv[1]);
    if (!d)
        return reply(c->fd, ST_NOT_FOUND) ? 1 : 0;

    pthread_mutex_lock(&d->lock);
    if (d->auth_lock_until > now) {
        pthread_mutex_unlock(&d->lock);
        return reply(c->fd, ST_LOCKED) ? 1 : 0;
    }
    if (strcmp(d->password, argv[3]) != 0) {
        d->auth_fails++;
        if (d->auth_fails >= 5) {
            d->auth_fails = 0;
            d->auth_lock_until = now + 300;   /* khoá 5 phút */
            locked = 1;
        }
        pthread_mutex_unlock(&d->lock);
        return reply(c->fd, locked ? ST_LOCKED : ST_AUTH_FAILED) ? 1 : 0;
    }
    d->auth_fails = 0;
    d->auth_lock_until = 0;
    pthread_mutex_unlock(&d->lock);

    if (strlen(argv[2]) >= AUTH_APP_ID_LEN)
        return reply(c->fd, ST_INVALID_VALUE) ? 1 : 0;
    /* CONNECT lại trên cùng kết nối: thu hồi token cũ trước */
    if (c->token[0] != '\0')
        auth_revoke_token(c->auth, c->token);
    if (auth_issue(c->auth, argv[2], token, sizeof token) != 0)
        return reply(c->fd, 500) ? 1 : 0;
    snprintf(c->token, sizeof c->token, "%s", token);
    return send_line(c->fd, "200 %s", token) == 0 ? 1 : 0;
}

/* INFO <device_id> <app_id> <token> -> 200 <mô tả> | 403 | 404 */
static int cmd_info(TcpClient *c, char **argv)
{
    Device *d;
    char desc[192];
    int rc;

    d = find_device(c->list, argv[1]);
    if (!d)
        return reply(c->fd, ST_NOT_FOUND) ? 1 : 0;
    if (!auth_check(c->auth, argv[2], argv[3]))
        return reply(c->fd, ST_FORBIDDEN) ? 1 : 0;
    pthread_mutex_lock(&d->lock);
    device_to_string(d, desc, sizeof desc);
    pthread_mutex_unlock(&d->lock);
    rc = send_line(c->fd, "200 %s", desc);
    return rc == 0 ? 1 : 0;
}

/* SET <device_id> <app_id> <token> <key> <value> -> 200 power=<watts>
 * Thứ tự bắt buộc (PLAN_2): tính điện năng theo công suất CŨ trong
 * khoảng [lần trước, now) -> device_set() đặt công suất mới -> hw_*(). */
static int cmd_set(TcpClient *c, char **argv)
{
    Device *d;
    int status, power;

    d = find_device(c->list, argv[1]);
    if (!d)
        return reply(c->fd, ST_NOT_FOUND) ? 1 : 0;
    if (!auth_check(c->auth, argv[2], argv[3]))
        return reply(c->fd, ST_FORBIDDEN) ? 1 : 0;

    pthread_mutex_lock(&d->lock);
    energy_meter_update(&d->meter, (double)d->power_w, time(NULL));
    status = device_set(d, argv[4], argv[5]);
    if (status == ST_OK) {
        switch (d->type) {
        case DEV_LIGHT: hw_light(d); break;
        case DEV_FAN:   hw_fan(d);   break;
        case DEV_AC:    hw_ac(d);    break;
        default:        status = ST_INVALID_VALUE; break;
        }
    }
    power = d->power_w;
    pthread_mutex_unlock(&d->lock);

    if (status != ST_OK)
        return reply(c->fd, status) ? 1 : 0;
    return send_line(c->fd, "200 power=%d", power) == 0 ? 1 : 0;
}

/* STATS <device_id> <app_id> <token> <DAY|MONTH|YEAR> <key>
 * -> 200 hours=<h> kwh=<k> | 400 | 403 | 404 | 422 */
static int cmd_stats(TcpClient *c, char **argv)
{
    Device *d;
    double hours, kwh;
    int rc;

    d = find_device(c->list, argv[1]);
    if (!d)
        return reply(c->fd, ST_NOT_FOUND) ? 1 : 0;
    if (!auth_check(c->auth, argv[2], argv[3]))
        return reply(c->fd, ST_FORBIDDEN) ? 1 : 0;

    pthread_mutex_lock(&d->lock);
    energy_meter_update(&d->meter, (double)d->power_w, time(NULL));
    rc = energy_stats(&d->meter, argv[4], argv[5], &hours, &kwh);
    pthread_mutex_unlock(&d->lock);

    if (rc != 0)
        return reply(c->fd, ST_INVALID_VALUE) ? 1 : 0;
    return send_line(c->fd, "200 hours=%.2f kwh=%.3f", hours, kwh) == 0
           ? 1 : 0;
}

/* PASSWD <device_id> <app_id> <token> <old> <new>
 * -> 200 | 401 (old sai) | 403 | 404 | 422 | 500 (không ghi được conf)
 * Đổi xong huỷ mọi token của app_id -> client phải CONNECT lại. */
static int cmd_passwd(TcpClient *c, char **argv)
{
    Device *d;
    const char *nw = argv[5];

    d = find_device(c->list, argv[1]);
    if (!d)
        return reply(c->fd, ST_NOT_FOUND) ? 1 : 0;
    if (!auth_check(c->auth, argv[2], argv[3]))
        return reply(c->fd, ST_FORBIDDEN) ? 1 : 0;
    pthread_mutex_lock(&d->lock);
    if (strcmp(d->password, argv[4]) != 0) {
        pthread_mutex_unlock(&d->lock);
        return reply(c->fd, ST_AUTH_FAILED) ? 1 : 0;
    }
    if (strlen(nw) >= DEV_PASSWD_LEN) {
        pthread_mutex_unlock(&d->lock);
        return reply(c->fd, ST_INVALID_VALUE) ? 1 : 0;
    }

    snprintf(d->password, sizeof d->password, "%s", nw);
    pthread_mutex_unlock(&d->lock);
    auth_revoke_app(c->auth, argv[2]);

    if (c->conf_path && config_save(c->conf_path, c->list) != 0)
        return reply(c->fd, 500) ? 1 : 0;
    return reply(c->fd, ST_OK) ? 1 : 0;
}

/* TIMER <id> <app> <token> ON|OFF <seconds>  -> 200 | 400/403/404/422
 * TIMER <id> <app> <token> CANCEL            -> 200 (huỷ lịch) */
static int cmd_timer(TcpClient *c, char **argv, int argc)
{
    Device *d;
    long sec;
    char *end;
    int action;

    d = find_device(c->list, argv[1]);
    if (!d)
        return reply(c->fd, ST_NOT_FOUND) ? 1 : 0;
    if (!auth_check(c->auth, argv[2], argv[3]))
        return reply(c->fd, ST_FORBIDDEN) ? 1 : 0;

    pthread_mutex_lock(&d->lock);
    if (argc == 5) {                    /* CANCEL */
        d->timer_at = 0;
        d->timer_action = 0;
        pthread_mutex_unlock(&d->lock);
        return reply(c->fd, ST_OK) ? 1 : 0;
    }

    if (strcmp(argv[4], "ON") == 0)
        action = 1;
    else if (strcmp(argv[4], "OFF") == 0)
        action = 2;
    else {
        pthread_mutex_unlock(&d->lock);
        return reply(c->fd, ST_BAD_REQUEST) ? 1 : 0;
    }
    sec = strtol(argv[5], &end, 10);
    if (*argv[5] == '\0' || *end != '\0' || sec < 1 || sec > 86400) {
        pthread_mutex_unlock(&d->lock);
        return reply(c->fd, ST_INVALID_VALUE) ? 1 : 0;
    }
    d->timer_at = time(NULL) + (time_t)sec;
    d->timer_action = action;
    pthread_mutex_unlock(&d->lock);
    return reply(c->fd, ST_OK) ? 1 : 0;
}

int tcp_handle_command(TcpClient *c, char *line)
{
    char *argv[PROTO_MAX_ARGS];
    int argc = proto_split(line, argv, PROTO_MAX_ARGS);

    if (argc < 1)
        return reply(c->fd, ST_BAD_REQUEST) ? 1 : 0;
    if (strcmp(argv[0], "QUIT") == 0)
        return 0;
    if (strcmp(argv[0], "CONNECT") == 0) {
        if (argc != 4)
            return reply(c->fd, ST_BAD_REQUEST) ? 1 : 0;
        return cmd_connect(c, argv);
    }
    if (strcmp(argv[0], "INFO") == 0) {
        if (argc != 4)
            return reply(c->fd, ST_BAD_REQUEST) ? 1 : 0;
        return cmd_info(c, argv);
    }
    if (strcmp(argv[0], "SET") == 0) {
        if (argc != 6)
            return reply(c->fd, ST_BAD_REQUEST) ? 1 : 0;
        return cmd_set(c, argv);
    }
    if (strcmp(argv[0], "PASSWD") == 0) {
        if (argc != 6)
            return reply(c->fd, ST_BAD_REQUEST) ? 1 : 0;
        return cmd_passwd(c, argv);
    }
    if (strcmp(argv[0], "STATS") == 0) {
        if (argc != 6)
            return reply(c->fd, ST_BAD_REQUEST) ? 1 : 0;
        return cmd_stats(c, argv);
    }
    if (strcmp(argv[0], "TIMER") == 0) {
        if (argc == 5 && strcmp(argv[4], "CANCEL") == 0)
            return cmd_timer(c, argv, argc);
        if (argc == 6)
            return cmd_timer(c, argv, argc);
        return reply(c->fd, ST_BAD_REQUEST) ? 1 : 0;
    }
    return reply(c->fd, ST_BAD_REQUEST) ? 1 : 0;
}

/* Vòng lặp phục vụ 1 client: đọc lệnh -> tcp_handle_command tới khi
 * client ngắt. Dùng chung cho mọi worker (A19). */
static void serve_client(TcpClient *c)
{
    LineReader r;
    char line[PROTO_MAX_LINE];

    line_reader_init(&r, c->fd);
    for (;;) {
        int rc = recv_line(&r, line, sizeof line);
        if (rc != 1)
            break;
        if (!tcp_handle_command(c, line))
            break;
    }
    close(c->fd);
    free(c);
}

static void queue_push(TcpServer *srv, TcpClient *c)
{
    TcpJob *job = malloc(sizeof *job);
    if (!job) {
        close(c->fd);
        free(c);
        return;
    }
    job->client = c;
    job->next = NULL;
    pthread_mutex_lock(&srv->qlock);
    if (srv->tail)
        srv->tail->next = job;
    else
        srv->head = job;
    srv->tail = job;
    pthread_cond_signal(&srv->qcv);
    pthread_mutex_unlock(&srv->qlock);
}

static void *worker_main(void *arg)
{
    TcpServer *srv = arg;

    for (;;) {
        TcpJob *job;

        pthread_mutex_lock(&srv->qlock);
        while (!srv->head && srv->running)
            pthread_cond_wait(&srv->qcv, &srv->qlock);
        if (!srv->head) {           /* stop và hàng đợi đã cạn */
            pthread_mutex_unlock(&srv->qlock);
            break;
        }
        job = srv->head;
        srv->head = job->next;
        if (!srv->head)
            srv->tail = NULL;
        pthread_mutex_unlock(&srv->qlock);

        serve_client(job->client);
        free(job);
    }
    return NULL;
}

static void *tcp_thread_main(void *arg)
{
    TcpServer *srv = arg;

    while (srv->running) {
        int cfd = accept(srv->fd, NULL, NULL);
        TcpClient *c;

        if (cfd < 0) {
            if (errno == EINTR)
                continue;
            break;              /* stop() đã shutdown listen socket */
        }
        c = malloc(sizeof *c);
        if (!c) {
            close(cfd);
            continue;
        }
        c->fd = cfd;
        c->list = srv->list;
        c->auth = srv->auth;
        c->conf_path = srv->conf_path;
        c->token[0] = '\0';
        queue_push(srv, c);
    }
    return NULL;
}

int tcp_server_start(TcpServer *srv, const DeviceList *list,
                     AuthTable *auth, const char *conf_path, int port)
{
    int i;

    memset(srv, 0, sizeof *srv);
    srv->fd = tcp_open(port);
    if (srv->fd < 0)
        return -1;
    srv->list = list;
    srv->auth = auth;
    srv->conf_path = conf_path;
    srv->running = 1;
    pthread_mutex_init(&srv->qlock, NULL);
    pthread_cond_init(&srv->qcv, NULL);

    for (i = 0; i < TCP_WORKERS; i++) {
        if (pthread_create(&srv->workers[i], NULL, worker_main, srv) != 0)
            break;
        srv->nworkers++;
    }
    if (srv->nworkers == 0 ||
        pthread_create(&srv->thread, NULL, tcp_thread_main, srv) != 0) {
        srv->running = 0;
        pthread_cond_broadcast(&srv->qcv);
        for (i = 0; i < srv->nworkers; i++)
            pthread_join(srv->workers[i], NULL);
        pthread_mutex_destroy(&srv->qlock);
        pthread_cond_destroy(&srv->qcv);
        close(srv->fd);
        srv->fd = -1;
        return -1;
    }
    return 0;
}

void tcp_server_stop(TcpServer *srv)
{
    int i;

    if (!srv || srv->fd < 0)
        return;
    srv->running = 0;
    shutdown(srv->fd, SHUT_RDWR);   /* đánh thức accept() đang chặn */
    pthread_join(srv->thread, NULL);
    close(srv->fd);
    srv->fd = -1;

    /* đánh thức worker: xử lý nốt client trong hàng đợi rồi thoát */
    pthread_mutex_lock(&srv->qlock);
    pthread_cond_broadcast(&srv->qcv);
    pthread_mutex_unlock(&srv->qlock);
    for (i = 0; i < srv->nworkers; i++)
        pthread_join(srv->workers[i], NULL);
    pthread_mutex_destroy(&srv->qlock);
    pthread_cond_destroy(&srv->qcv);
}
