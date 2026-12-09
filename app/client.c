#include "client.h"

#include "protocol.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

int client_set_recv_timeout(int fd, int timeout_ms)
{
    if (fd < 0 || timeout_ms < 0) {
        errno = EINVAL;
        return -1;
    }

    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    return setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

int client_connect(const char *host, const char *service, int timeout_ms)
{
    if (host == NULL || service == NULL || *host == '\0' || *service == '\0') {
        errno = EINVAL;
        return -1;
    }

    struct addrinfo hints;
    struct addrinfo *resolved = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    int gai_status = getaddrinfo(host, service, &hints, &resolved);
    if (gai_status != 0) {
        errno = EAI_FAIL;
        return -1;
    }

    int fd = -1;
    for (struct addrinfo *p = resolved; p != NULL; p = p->ai_next) {
        int flags, cr = -1;

        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0)
            continue;

        /* connect() non-blocking + select(timeout): host chết/rút điện
         * không làm app treo chờ TCP timeout của hệ điều hành (B10). */
        flags = fcntl(fd, F_GETFL, 0);
        if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            close(fd);
            fd = -1;
            continue;
        }
        cr = connect(fd, p->ai_addr, p->ai_addrlen);
        if (cr < 0 && errno == EINPROGRESS) {
            fd_set wfds;
            struct timeval tv;
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;
            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
                int err = 0;
                socklen_t elen = sizeof err;
                if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0) {
                    cr = err ? -1 : 0;
                    if (err)
                        errno = err;   /* giữ ECONNREFUSED/ETIMEDOUT cho caller */
                }
            } else {
                errno = ETIMEDOUT;
            }
        }
        fcntl(fd, F_SETFL, flags);
        if (cr == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(resolved);

    if (fd < 0)
        return -1;
    if (client_set_recv_timeout(fd, timeout_ms) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int client_send(int fd, const char *line)
{
    if (fd < 0 || line == NULL) {
        errno = EINVAL;
        return -1;
    }
    size_t len = strlen(line);
    if (len == 0) {
        errno = EINVAL;
        return -1;
    }
    if (line[len - 1] == '\n')
        return send_all(fd, line, len);

    char framed[PROTO_MAX_LINE + 2];
    if (len > PROTO_MAX_LINE - 1) {
        errno = EMSGSIZE;
        return -1;
    }
    memcpy(framed, line, len);
    framed[len] = '\n';
    framed[len + 1] = '\0';
    return send_all(fd, framed, len + 1);
}

int client_recv(int fd, char *out, size_t cap)
{
    if (fd < 0 || out == NULL || cap == 0) {
        errno = EINVAL;
        return -1;
    }
    LineReader reader;
    line_reader_init(&reader, fd);
    return recv_line(&reader, out, cap);
}

int client_exchange(int fd, const char *send, char *recv, size_t cap)
{
    if (client_send(fd, send) < 0)
        return -1;
    return client_recv(fd, recv, cap);
}

void client_close(int fd)
{
    if (fd >= 0)
        close(fd);
}

/* ---- B6: quét UDP ------------------------------------------------------- */

static int already_found(const DiscoveredDevice *out, int n, const char *id)
{
    int i;
    for (i = 0; i < n; i++)
        if (strcmp(out[i].id, id) == 0)
            return 1;
    return 0;
}

/* Parse "DEVICE <id> <type> <port> <name>" từ 1 datagram. */
static int parse_device_line(char *line, DiscoveredDevice *d)
{
    char *argv[PROTO_MAX_ARGS];
    int argc = proto_split(line, argv, PROTO_MAX_ARGS);
    char *end;
    long port;

    if (argc != 5 || strcmp(argv[0], "DEVICE") != 0)
        return -1;
    port = strtol(argv[3], &end, 10);
    if (*end != '\0' || port <= 0 || port > 65535)
        return -1;

    snprintf(d->id, sizeof d->id, "%s", argv[1]);
    snprintf(d->type, sizeof d->type, "%s", argv[2]);
    d->port = (int)port;
    /* name (argv[4]) không có trong DiscoveredDevice: model chỉ cần
     * id/type/ip/port; tên thiết bị lấy từ devices.conf phía server. */
    return 0;
}

int client_scan_ex(const char *app_id, const char *dest_host, int dest_port,
                   DiscoveredDevice *out, int max, int window_ms)
{
    int fd = -1, n = 0;
    struct sockaddr_in dst;
    char msg[128];
    int msg_len;
    struct timespec deadline;

    if (!app_id || !dest_host || !out || max <= 0 || window_ms <= 0) {
        errno = EINVAL;
        return -1;
    }

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    {
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
    }

    /* bind cổng ephemeral để nhận phản hồi */
    {
        struct sockaddr_in any;
        memset(&any, 0, sizeof any);
        any.sin_family = AF_INET;
        any.sin_addr.s_addr = htonl(INADDR_ANY);
        any.sin_port = 0;
        if (bind(fd, (struct sockaddr *)&any, sizeof any) != 0) {
            close(fd);
            return -1;
        }
    }

    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons((uint16_t)dest_port);
    if (inet_pton(AF_INET, dest_host, &dst.sin_addr) != 1) {
        /* hỗ trợ hostname qua getaddrinfo đơn giản */
        struct addrinfo hints, *res = NULL;
        char port_str[8];
        snprintf(port_str, sizeof port_str, "%d", dest_port);
        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(dest_host, port_str, &hints, &res) != 0 || !res) {
            close(fd);
            return -1;
        }
        memcpy(&dst, res->ai_addr, sizeof dst);
        freeaddrinfo(res);
    }

    msg_len = snprintf(msg, sizeof msg, "SCAN %s\n", app_id);
    if (sendto(fd, msg, (size_t)msg_len, 0,
               (struct sockaddr *)&dst, sizeof dst) < 0) {
        close(fd);
        return -1;
    }

    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_sec += window_ms / 1000;
    deadline.tv_nsec += (long)(window_ms % 1000) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }

    while (n < max) {
        struct timespec now, left;
        struct timeval tv;
        fd_set rfds;
        char buf[PROTO_MAX_LINE];
        struct sockaddr_in from;
        socklen_t fromlen = sizeof from;
        ssize_t len;
        int rc;

        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec > deadline.tv_sec ||
            (now.tv_sec == deadline.tv_sec && now.tv_nsec >= deadline.tv_nsec))
            break;
        left.tv_sec = deadline.tv_sec - now.tv_sec;
        left.tv_nsec = deadline.tv_nsec - now.tv_nsec;
        if (left.tv_nsec < 0) {
            left.tv_sec--;
            left.tv_nsec += 1000000000L;
        }
        tv.tv_sec = left.tv_sec;
        tv.tv_usec = left.tv_nsec / 1000;

        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        rc = select(fd + 1, &rfds, NULL, NULL, &tv);
        if (rc <= 0)
            break;

        len = recvfrom(fd, buf, sizeof buf - 1, 0,
                       (struct sockaddr *)&from, &fromlen);
        if (len <= 0)
            continue;
        buf[len] = '\0';
        buf[strcspn(buf, "\r\n")] = '\0';

        if (parse_device_line(buf, &out[n]) == 0 &&
            !already_found(out, n, out[n].id)) {
            inet_ntop(AF_INET, &from.sin_addr, out[n].ip, sizeof out[n].ip);
            n++;
        }
    }

    close(fd);
    return n;
}

int client_scan(const char *app_id, DiscoveredDevice *out, int max)
{
    return client_scan_ex(app_id, "255.255.255.255", PROTO_UDP_PORT,
                          out, max, SCAN_WINDOW_MS);
}

/* ---- B8/B9: CONNECT / PASSWD -------------------------------------------- */

/* "200 ..." -> ST_OK; "<code> ..." -> mã trạng thái; còn lại -> -1. */
static int parse_status(const char *reply)
{
    char *end;
    long code;

    if (strncmp(reply, "200 ", 4) == 0)
        return ST_OK;
    code = strtol(reply, &end, 10);
    if (end != reply && *end == ' ')
        return (int)code;
    return -1;
}

int client_connect_device(const char *host, int port, const char *id,
                          const char *app_id, const char *password,
                          char *token, size_t token_cap, int timeout_ms)
{
    char service[8];
    char cmd[PROTO_MAX_LINE];
    char reply[PROTO_MAX_LINE];
    int fd, rc;

    if (!host || !id || !app_id || !password || !token || token_cap == 0) {
        errno = EINVAL;
        return -1;
    }
    snprintf(service, sizeof service, "%d", port);
    snprintf(cmd, sizeof cmd, "CONNECT %s %s %s", id, app_id, password);

    fd = client_connect(host, service, timeout_ms);
    if (fd < 0)
        return -1;

    rc = client_exchange(fd, cmd, reply, sizeof reply);
    client_close(fd);
    if (rc != 1)
        return -1;

    reply[strcspn(reply, "\r\n")] = '\0';
    if (strncmp(reply, "200 ", 4) == 0) {
        const char *t = reply + 4;
        if (strlen(t) >= token_cap)
            return -1;
        strcpy(token, t);
        return ST_OK;
    }
    return parse_status(reply);
}

/* B9: PASSWD <id> <app_id> <token> <old> <new> -> mã trạng thái / -1.
 * Thành công thì server huỷ mọi token của app -> phải CONNECT lại. */
int client_passwd_device(const char *host, int port, const char *id,
                         const char *app_id, const char *token,
                         const char *old_pw, const char *new_pw,
                         int timeout_ms)
{
    char service[8];
    char cmd[PROTO_MAX_LINE];
    char reply[PROTO_MAX_LINE];
    int fd, rc;

    if (!host || !id || !app_id || !token || !old_pw || !new_pw) {
        errno = EINVAL;
        return -1;
    }
    snprintf(service, sizeof service, "%d", port);
    snprintf(cmd, sizeof cmd, "PASSWD %s %s %s %s %s",
             id, app_id, token, old_pw, new_pw);

    fd = client_connect(host, service, timeout_ms);
    if (fd < 0)
        return -1;
    rc = client_exchange(fd, cmd, reply, sizeof reply);
    client_close(fd);
    if (rc != 1)
        return -1;

    reply[strcspn(reply, "\r\n")] = '\0';
    return parse_status(reply);
}

static int protocol_field_valid(const char *field)
{
    return field && *field && strpbrk(field, " \t\r\n") == NULL;
}

static int exchange_device_command(const char *host, int port,
                                   const char *command, char *reply,
                                   size_t reply_cap, int timeout_ms)
{
    char service[8];
    int fd, rc;

    if (!host || !*host || !command || !reply || reply_cap == 0 ||
        port <= 0 || port > 65535) {
        errno = EINVAL;
        return -1;
    }
    snprintf(service, sizeof service, "%d", port);
    fd = client_connect(host, service, timeout_ms);
    if (fd < 0)
        return -1;
    rc = client_exchange(fd, command, reply, reply_cap);
    client_close(fd);
    if (rc != 1)
        return -1;
    reply[strcspn(reply, "\r\n")] = '\0';
    return 0;
}

static int response_payload(const char *reply, char *payload, size_t cap)
{
    const char *body;
    size_t len;

    if (strncmp(reply, "200 ", 4) != 0)
        return parse_status(reply);
    if (!payload || cap == 0) {
        errno = EINVAL;
        return -1;
    }
    body = reply + 4;
    len = strlen(body);
    if (len >= cap) {
        errno = EMSGSIZE;
        return -1;
    }
    memcpy(payload, body, len + 1);
    return ST_OK;
}

int client_send_set(const char *host, int port, const char *id,
                    const char *app_id, const char *token,
                    const char *key, const char *value, int timeout_ms)
{
    char command[PROTO_MAX_LINE];
    char reply[PROTO_MAX_LINE];
    int n;

    if (!protocol_field_valid(id) || !protocol_field_valid(app_id) ||
        !protocol_field_valid(token) || !protocol_field_valid(key) ||
        !protocol_field_valid(value)) {
        errno = EINVAL;
        return -1;
    }
    n = snprintf(command, sizeof command, "SET %s %s %s %s %s",
                 id, app_id, token, key, value);
    if (n < 0 || (size_t)n >= sizeof command) {
        errno = EMSGSIZE;
        return -1;
    }
    if (exchange_device_command(host, port, command, reply, sizeof reply,
                                timeout_ms) < 0)
        return -1;
    return parse_status(reply);
}

int client_get_info(const char *host, int port, const char *id,
                    const char *app_id, const char *token,
                    char *info, size_t info_cap, int timeout_ms)
{
    char command[PROTO_MAX_LINE];
    char reply[PROTO_MAX_LINE];
    int n;

    if (!protocol_field_valid(id) || !protocol_field_valid(app_id) ||
        !protocol_field_valid(token) || !info || info_cap == 0) {
        errno = EINVAL;
        return -1;
    }
    n = snprintf(command, sizeof command, "INFO %s %s %s", id, app_id, token);
    if (n < 0 || (size_t)n >= sizeof command) {
        errno = EMSGSIZE;
        return -1;
    }
    if (exchange_device_command(host, port, command, reply, sizeof reply,
                                timeout_ms) < 0)
        return -1;
    return response_payload(reply, info, info_cap);
}

int client_get_stats(const char *host, int port, const char *id,
                     const char *app_id, const char *token,
                     const char *period, const char *date,
                     char *stats, size_t stats_cap, int timeout_ms)
{
    char command[PROTO_MAX_LINE];
    char reply[PROTO_MAX_LINE];
    int n;

    if (!protocol_field_valid(id) || !protocol_field_valid(app_id) ||
        !protocol_field_valid(token) || !protocol_field_valid(period) ||
        !protocol_field_valid(date) || !stats || stats_cap == 0) {
        errno = EINVAL;
        return -1;
    }
    n = snprintf(command, sizeof command, "STATS %s %s %s %s %s",
                 id, app_id, token, period, date);
    if (n < 0 || (size_t)n >= sizeof command) {
        errno = EMSGSIZE;
        return -1;
    }
    if (exchange_device_command(host, port, command, reply, sizeof reply,
                                timeout_ms) < 0)
        return -1;
    return response_payload(reply, stats, stats_cap);
}

int client_send_timer(const char *host, int port, const char *id,
                      const char *app_id, const char *token,
                      const char *action, long seconds, int timeout_ms)
{
    char command[PROTO_MAX_LINE];
    char reply[PROTO_MAX_LINE];
    int n, cancel;

    if (!protocol_field_valid(id) || !protocol_field_valid(app_id) ||
        !protocol_field_valid(token) || !protocol_field_valid(action)) {
        errno = EINVAL;
        return -1;
    }
    cancel = strcmp(action, "CANCEL") == 0;
    if (!cancel && strcmp(action, "ON") != 0 && strcmp(action, "OFF") != 0) {
        errno = EINVAL;
        return -1;
    }
    if (!cancel && (seconds < 1 || seconds > 86400)) {
        errno = EINVAL;
        return -1;
    }
    if (cancel)
        n = snprintf(command, sizeof command, "TIMER %s %s %s CANCEL",
                     id, app_id, token);
    else
        n = snprintf(command, sizeof command, "TIMER %s %s %s %s %ld",
                     id, app_id, token, action, seconds);
    if (n < 0 || (size_t)n >= sizeof command) {
        errno = EMSGSIZE;
        return -1;
    }
    if (exchange_device_command(host, port, command, reply, sizeof reply,
                                timeout_ms) < 0)
        return -1;
    return parse_status(reply);
}
