#ifndef CLIENT_H
#define CLIENT_H

#include <stddef.h>

#include "model.h"

/* Thiết bị tìm thấy qua UDP scan. */
typedef struct {
    char id[MODEL_ID_LEN];
    char type[MODEL_TYPE_LEN];
    char ip[MODEL_IP_LEN];
    int  port;
} DiscoveredDevice;

#define SCAN_WINDOW_MS 2000   /* quét trong 2 giây */
#define SCAN_MAX       64

int client_connect(const char *host, const char *service, int timeout_ms);
int client_set_recv_timeout(int fd, int timeout_ms);
int client_send(int fd, const char *line);
int client_recv(int fd, char *out, size_t cap);
int client_exchange(int fd, const char *send, char *recv, size_t cap);
void client_close(int fd);

/* B6: broadcast "SCAN <app_id>" tới dest_host:dest_port (thường
 * "255.255.255.255", PROTO_UDP_PORT), gom phản hồi "DEVICE ..." trong
 * window_ms mili-giây, khử trùng theo id. Trả số thiết bị tìm thấy,
 * -1 nếu lỗi socket. */
int client_scan_ex(const char *app_id, const char *dest_host, int dest_port,
                   DiscoveredDevice *out, int max, int window_ms);

/* Quét broadcast mặc định: 255.255.255.255:PROTO_UDP_PORT, 2 giây. */
int client_scan(const char *app_id, DiscoveredDevice *out, int max);

/* B8: CONNECT <id> <app_id> <password> tới host:port.
 * Trả mã trạng thái server (ST_OK=200 khi thành công, token ghi vào
 * token/cap), hoặc -1 nếu lỗi mạng/giao thức. */
int client_connect_device(const char *host, int port, const char *id,
                          const char *app_id, const char *password,
                          char *token, size_t token_cap, int timeout_ms);

/* B9: PASSWD tới host:port. Trả mã trạng thái (ST_OK khi đổi được),
 * hoặc -1 nếu lỗi mạng/giao thức. Thành công -> token cũ bị thu hồi,
 * app phải CONNECT lại bằng mật khẩu mới. */
int client_passwd_device(const char *host, int port, const char *id,
                         const char *app_id, const char *token,
                         const char *old_pw, const char *new_pw,
                         int timeout_ms);

/* B11: gửi SET, lấy INFO hoặc STATS. Trả mã trạng thái server; -1 nếu
 * lỗi đầu vào, mạng hoặc response không hợp lệ. Payload 200 được ghi ra
 * info/stats tương ứng. */
int client_send_set(const char *host, int port, const char *id,
                    const char *app_id, const char *token,
                    const char *key, const char *value, int timeout_ms);
int client_get_info(const char *host, int port, const char *id,
                    const char *app_id, const char *token,
                    char *info, size_t info_cap, int timeout_ms);
int client_get_stats(const char *host, int port, const char *id,
                     const char *app_id, const char *token,
                     const char *period, const char *date,
                     char *stats, size_t stats_cap, int timeout_ms);

/* B16: TIMER <id> <app_id> <token> ON|OFF <seconds> hoặc CANCEL.
 * action: "ON" / "OFF" (can seconds >= 1) hoặc "CANCEL" (seconds bo qua).
 * Tra ma trang thai server; -1 neu loi mang/giao thuc/dau vao. */
int client_send_timer(const char *host, int port, const char *id,
                      const char *app_id, const char *token,
                      const char *action, long seconds, int timeout_ms);

#endif
