/* Server phía device_sim: UDP discovery (cổng PROTO_UDP_PORT) trả lời
 * "DEVICE ..." khi nhận "SCAN <app_id>". TCP server thêm ở A7. */
#ifndef SERVER_H
#define SERVER_H

#include <pthread.h>
#include <sys/socket.h>
#include <sys/types.h>

#include "auth.h"
#include "device.h"

#define TCP_WORKERS 16       /* số luồng worker phục vụ client (A19) */

/* 1 tiến trình UDP discovery: socket + luồng recvfrom. */
typedef struct {
    int          fd;        /* -1 khi chưa mở/đã đóng */
    pthread_t    thread;
    volatile int running;
    const DeviceList *list;
} UdpServer;

/* Mở socket UDP, SO_REUSEADDR + timeout nhận 200ms (để stop() join nhanh).
 * Trả fd >= 0, -1 nếu lỗi (errno giữ nguyên). port=0 -> hệ điều hành chọn. */
int udp_open(int port);

/* Xử lý 1 datagram: nếu là "SCAN [app_id]" thì gửi "DEVICE <id> <type>
 * <tcp_port> <name>" cho từng thiết bị về địa chỉ from.
 * Datagram khác bị bỏ qua (UDP không có mã lỗi). */
void udp_handle_datagram(int sock, const DeviceList *list,
                         char *buf, ssize_t len,
                         const struct sockaddr *from, socklen_t fromlen);

/* Vòng lặp nhận datagram -> udp_handle_datagram. Chặn tới khi *stop == 0
 * (kiểm tra sau mỗi lần recvfrom/timeout). */
void udp_serve_loop(int sock, const DeviceList *list, volatile int *stop);

/* Mở socket + tạo luồng udp_serve_loop. 0 ok, -1 lỗi. */
int  udp_server_start(UdpServer *srv, const DeviceList *list, int port);
void udp_server_stop(UdpServer *srv);

/* ---- TCP :50001 --------------------------------------------------------- */

/* Ngữ cảnh 1 kết nối client: socket + bảng thiết bị + bảng token. */
typedef struct {
    int fd;
    const DeviceList *list;
    AuthTable *auth;
    const char *conf_path;  /* devices.conf để PASSWD ghi lại; NULL = không lưu */
    char token[AUTH_TOKEN_LEN + 1];  /* token đã cấp cho kết nối này (rỗng = chưa CONNECT) */
} TcpClient;

/* 1 tiến trình TCP: socket listen + luồng accept đẩy client vào hàng
 * đợi; TCP_WORKERS luồng worker xử lý (A19: thread pool thay vì
 * 1 luồng/client -> giới hạn số luồng, chịu tải tốt hơn). */
typedef struct TcpJob {
    TcpClient *client;
    struct TcpJob *next;
} TcpJob;

typedef struct {
    int          fd;        /* listen socket, -1 khi chưa mở/đã đóng */
    pthread_t    thread;    /* luồng accept */
    volatile int running;
    const DeviceList *list;
    AuthTable *auth;
    const char *conf_path;
    /* hàng đợi client chờ worker */
    pthread_mutex_t qlock;
    pthread_cond_t  qcv;
    TcpJob         *head, *tail;
    pthread_t       workers[TCP_WORKERS];
    int             nworkers;
} TcpServer;

/* Mở socket TCP listen (SO_REUSEADDR, backlog 128). Trả fd hoặc -1. */
int tcp_open(int port);

/* Phân lệnh 1 dòng (đã bỏ '\n'). Trả 1: client còn tiếp tục;
 * 0: ngắt kết nối (QUIT) hoặc lỗi gửi.
 * A8: CONNECT + INFO (kiểm token). A9: PASSWD. A11: SET.
 * A13-A14: STATS (giờ/kWh theo ngày/tháng/năm) + mutex từng thiết bị. */
int tcp_handle_command(TcpClient *c, char *line);

/* Mở socket + tạo luồng accept. 0 ok, -1 lỗi. conf_path truyền xuống
 * TcpClient để PASSWD ghi lại devices.conf (có thể NULL). */
int  tcp_server_start(TcpServer *srv, const DeviceList *list,
                      AuthTable *auth, const char *conf_path, int port);
void tcp_server_stop(TcpServer *srv);

#endif
