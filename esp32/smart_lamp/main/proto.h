/* Giao thuc text giong common/protocol.c cua ban Linux.
 * Chep toi thieu: send_all/send_line/recv_line/proto_split/status. */
#ifndef PROTO_H
#define PROTO_H

#include <stdarg.h>
#include <stddef.h>

#define PROTO_UDP_PORT  50000
#define PROTO_TCP_PORT  50001
#define PROTO_MAX_LINE  512
#define PROTO_MAX_ARGS  8

#define ST_OK             200
#define ST_BAD_REQUEST    400
#define ST_AUTH_FAILED    401
#define ST_FORBIDDEN      403
#define ST_NOT_FOUND      404
#define ST_INVALID_VALUE  422
#define ST_LOCKED         429

const char *proto_status_text(int code);
int send_all(int fd, const void *buf, size_t len);
int send_line(int fd, const char *fmt, ...);

typedef struct {
    int    fd;
    char   buf[PROTO_MAX_LINE];
    size_t len;
} LineReader;

void line_reader_init(LineReader *r, int fd);
int recv_line(LineReader *r, char *out, size_t cap);
int proto_split(char *line, char *argv[], int max);

#endif
