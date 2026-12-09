#include "device.h"
#include "proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_random.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "DEVICE";

typedef struct {
    char token[AUTH_TOKEN_LEN + 1];
    char app_id[AUTH_APP_ID_LEN + 1];
    time_t issued;
} AuthTok;

static int          s_on;
static int          s_timer_action;      /* 0 khong co, 1 BAT, 2 TAT */
static time_t       s_timer_at;
static double       s_wh;                /* Wh tich luy (khong reset) */
static double       s_sec_on;
static time_t       s_last_tick;
static AuthTok      s_tokens[AUTH_MAX];
static int          s_ntok;
static int          s_auth_fails;
static time_t       s_lock_until;
static char         s_password[32] = DEV_PASSWD;

void device_hw_set(int on)
{
    extern void lamp_hw_set(int on);
    lamp_hw_set(on);
}

static void apply_power(int on)
{
    if (on == s_on)
        return;
    s_on = on;
    device_hw_set(on);
    ESP_LOGI(TAG, "Den: %s", on ? "BAT" : "TAT");
}

static int auth_find(const char *app_id, const char *token)
{
    int i;
    time_t now = time(NULL);
    for (i = 0; i < s_ntok; i++) {
        if (s_tokens[i].issued > 0 && now - s_tokens[i].issued > AUTH_TOKEN_TTL)
            continue;
        if (strcmp(s_tokens[i].token, token) == 0 &&
            strcmp(s_tokens[i].app_id, app_id) == 0)
            return 1;
    }
    return 0;
}

static int auth_issue(const char *app_id, char *out, size_t cap)
{
    static const char hex[] = "0123456789abcdef";
    unsigned char b[AUTH_TOKEN_LEN / 2];
    int i;

    if (strlen(app_id) >= AUTH_APP_ID_LEN || s_ntok >= AUTH_MAX)
        return -1;
    for (i = 0; i < AUTH_TOKEN_LEN / 2; i++)
        b[i] = (unsigned char)esp_random();
    for (i = 0; i < AUTH_TOKEN_LEN / 2; i++) {
        out[i * 2] = hex[b[i] >> 4];
        out[i * 2 + 1] = hex[b[i] & 0x0f];
    }
    out[AUTH_TOKEN_LEN] = '\0';
    snprintf(s_tokens[s_ntok].token, sizeof s_tokens[s_ntok].token,
             "%s", out);
    snprintf(s_tokens[s_ntok].app_id, sizeof s_tokens[s_ntok].app_id,
             "%s", app_id);
    s_tokens[s_ntok].issued = time(NULL);
    s_ntok++;
    return 0;
}

static void auth_revoke_app(const char *app_id)
{
    int i = 0;
    while (i < s_ntok) {
        if (strcmp(s_tokens[i].app_id, app_id) == 0) {
            s_tokens[i] = s_tokens[s_ntok - 1];
            s_ntok--;
        } else {
            i++;
        }
    }
}

static int reply(int fd, int code)
{
    return send_line(fd, "%d %s", code, proto_status_text(code)) == 0;
}

static int parse_int_strict(const char *s, long *out)
{
    char *end;
    long v;
    if (!s || !*s)
        return -1;
    v = strtol(s, &end, 10);
    if (end == s || *end != '\0')
        return -1;
    *out = v;
    return 0;
}

/* CONNECT <id> <app> <password> */
static int cmd_connect(int fd, char **argv)
{
    char token[AUTH_TOKEN_LEN + 1];
    time_t now = time(NULL);

    if (strcmp(argv[1], DEV_ID) != 0)
        return reply(fd, ST_NOT_FOUND) ? 1 : 0;

    if (s_lock_until > now) {
        reply(fd, ST_LOCKED);
        return 1;
    }
    if (strcmp(s_password, argv[3]) != 0) {
        s_auth_fails++;
        if (s_auth_fails >= 5) {
            s_auth_fails = 0;
            s_lock_until = now + 300;
            reply(fd, ST_LOCKED);
        } else {
            reply(fd, ST_AUTH_FAILED);
        }
        return 1;
    }
    s_auth_fails = 0;
    s_lock_until = 0;

    if (strlen(argv[2]) >= AUTH_APP_ID_LEN)
        return reply(fd, ST_INVALID_VALUE) ? 1 : 0;
    if (auth_issue(argv[2], token, sizeof token) != 0)
        return reply(fd, 500) ? 1 : 0;
    return send_line(fd, "200 %s", token) == 0 ? 1 : 0;
}

static int cmd_info(int fd, char **argv)
{
    if (strcmp(argv[1], DEV_ID) != 0)
        return reply(fd, ST_NOT_FOUND) ? 1 : 0;
    if (!auth_find(argv[2], argv[3]))
        return reply(fd, ST_FORBIDDEN) ? 1 : 0;
    return send_line(fd, "200 type=light on=%d power=%d",
                     s_on, s_on ? DEV_POWER_W : 0) == 0 ? 1 : 0;
}

static int cmd_set(int fd, char **argv)
{
    if (strcmp(argv[1], DEV_ID) != 0)
        return reply(fd, ST_NOT_FOUND) ? 1 : 0;
    if (!auth_find(argv[2], argv[3]))
        return reply(fd, ST_FORBIDDEN) ? 1 : 0;
    if (strcmp(argv[4], "power") != 0)
        return reply(fd, ST_BAD_REQUEST) ? 1 : 0;
    if (strcmp(argv[5], "on") == 0)
        apply_power(1);
    else if (strcmp(argv[5], "off") == 0)
        apply_power(0);
    else
        return reply(fd, ST_INVALID_VALUE) ? 1 : 0;
    return send_line(fd, "200 power=%d", s_on ? DEV_POWER_W : 0) == 0
           ? 1 : 0;
}

static int cmd_stats(int fd, char **argv)
{
    /* Don gian: tra tong tich luy, bo qua period/key (app gui dung cu phap) */
    if (strcmp(argv[1], DEV_ID) != 0)
        return reply(fd, ST_NOT_FOUND) ? 1 : 0;
    if (!auth_find(argv[2], argv[3]))
        return reply(fd, ST_FORBIDDEN) ? 1 : 0;
    if (strcmp(argv[4], "DAY") != 0 && strcmp(argv[4], "MONTH") != 0 &&
        strcmp(argv[4], "YEAR") != 0)
        return reply(fd, ST_INVALID_VALUE) ? 1 : 0;
    return send_line(fd, "200 hours=%.2f kwh=%.3f",
                     s_sec_on / 3600.0, s_wh / 1000.0) == 0 ? 1 : 0;
}

static int cmd_passwd(int fd, char **argv)
{
    if (strcmp(argv[1], DEV_ID) != 0)
        return reply(fd, ST_NOT_FOUND) ? 1 : 0;
    if (!auth_find(argv[2], argv[3]))
        return reply(fd, ST_FORBIDDEN) ? 1 : 0;
    if (strcmp(s_password, argv[4]) != 0)
        return reply(fd, ST_AUTH_FAILED) ? 1 : 0;
    if (strlen(argv[5]) >= sizeof s_password)
        return reply(fd, ST_INVALID_VALUE) ? 1 : 0;
    snprintf(s_password, sizeof s_password, "%s", argv[5]);
    auth_revoke_app(argv[2]);
    return reply(fd, ST_OK) ? 1 : 0;
}

static int cmd_timer(int fd, char **argv, int argc)
{
    long sec;

    if (strcmp(argv[1], DEV_ID) != 0)
        return reply(fd, ST_NOT_FOUND) ? 1 : 0;
    if (!auth_find(argv[2], argv[3]))
        return reply(fd, ST_FORBIDDEN) ? 1 : 0;

    if (argc == 5) {                    /* CANCEL */
        s_timer_at = 0;
        s_timer_action = 0;
        return reply(fd, ST_OK) ? 1 : 0;
    }
    if (strcmp(argv[4], "ON") == 0)
        s_timer_action = 1;
    else if (strcmp(argv[4], "OFF") == 0)
        s_timer_action = 2;
    else
        return reply(fd, ST_BAD_REQUEST) ? 1 : 0;

    if (parse_int_strict(argv[5], &sec) != 0 || sec < 1 || sec > 86400)
        return reply(fd, ST_INVALID_VALUE) ? 1 : 0;
    s_timer_at = time(NULL) + (time_t)sec;
    return reply(fd, ST_OK) ? 1 : 0;
}

int device_handle_command(int fd, char *line)
{
    char *argv[PROTO_MAX_ARGS];
    int argc = proto_split(line, argv, PROTO_MAX_ARGS);

    if (argc < 1)
        return reply(fd, ST_BAD_REQUEST) ? 1 : 0;
    if (strcmp(argv[0], "QUIT") == 0)
        return 0;
    if (strcmp(argv[0], "CONNECT") == 0) {
        if (argc != 4)
            return reply(fd, ST_BAD_REQUEST) ? 1 : 0;
        return cmd_connect(fd, argv);
    }
    if (strcmp(argv[0], "INFO") == 0) {
        if (argc != 4)
            return reply(fd, ST_BAD_REQUEST) ? 1 : 0;
        return cmd_info(fd, argv);
    }
    if (strcmp(argv[0], "SET") == 0) {
        if (argc != 6)
            return reply(fd, ST_BAD_REQUEST) ? 1 : 0;
        return cmd_set(fd, argv);
    }
    if (strcmp(argv[0], "PASSWD") == 0) {
        if (argc != 6)
            return reply(fd, ST_BAD_REQUEST) ? 1 : 0;
        return cmd_passwd(fd, argv);
    }
    if (strcmp(argv[0], "STATS") == 0) {
        if (argc != 6)
            return reply(fd, ST_BAD_REQUEST) ? 1 : 0;
        return cmd_stats(fd, argv);
    }
    if (strcmp(argv[0], "TIMER") == 0) {
        if (argc == 5 && strcmp(argv[4], "CANCEL") == 0)
            return cmd_timer(fd, argv, argc);
        if (argc == 6)
            return cmd_timer(fd, argv, argc);
        return reply(fd, ST_BAD_REQUEST) ? 1 : 0;
    }
    return reply(fd, ST_BAD_REQUEST) ? 1 : 0;
}

void device_tick(void)
{
    time_t now = time(NULL);
    double dt;

    if (s_last_tick == 0) {
        s_last_tick = now;
        return;
    }
    dt = difftime(now, s_last_tick);
    s_last_tick = now;

    if (s_timer_action && s_timer_at && now >= s_timer_at) {
        apply_power(s_timer_action == 1);
        s_timer_at = 0;
        s_timer_action = 0;
    }
    if (s_on) {
        s_sec_on += dt;
        s_wh += (DEV_POWER_W * dt) / 3600.0;
    }
}

int device_is_on(void)
{
    return s_on;
}

void device_set_on(int on)
{
    apply_power(on ? 1 : 0);
}

void device_init(void)
{
    memset(s_tokens, 0, sizeof s_tokens);
    s_ntok = 0;
    s_on = 0;
    s_timer_at = 0;
    s_timer_action = 0;
    s_wh = 0;
    s_sec_on = 0;
    s_auth_fails = 0;
    s_lock_until = 0;
    s_last_tick = time(NULL);
}
