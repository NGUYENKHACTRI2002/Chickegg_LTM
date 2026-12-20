/** @file client/remote.c  Cài đặt quét UDP và gửi lệnh TCP; mô tả hàm xem client/remote.h. */
#include "client/remote.h"

#include "common/net.h"
#include "common/proto.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

int scan_devices(const char *broadcast_ip, const char *appid,
                 struct found_dev *out, int max)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons((uint16_t)SCAN_PORT);
    inet_pton(AF_INET, broadcast_ip, &dst.sin_addr);

    char req[64];
    snprintf(req, sizeof req, "SCAN %s", appid);
    sendto(fd, req, strlen(req), 0, (struct sockaddr *)&dst, sizeof dst);

    struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    int n = 0;
    while(1) {
        char buf[300];
        struct sockaddr_in src;
        socklen_t sl = sizeof src;
        ssize_t r = recvfrom(fd, buf, sizeof buf - 1, 0,
                             (struct sockaddr *)&src, &sl);
        if (r <= 0)
            break;
        buf[r] = '\0';
        buf[strcspn(buf, "\r\n")] = '\0';
        if (strncmp(buf, "DEVICE ", 7) != 0)
            continue;
        char id[16], type[16];
        int port = 0;
        if (sscanf(buf, "DEVICE %8s %15s %d", id, type, &port) != 3)
            continue;
        if (port <= 0 || port > 65535)
            continue;
        int dup = 0, i;
        for (i = 0; i < n; i++)
            if (strcmp(out[i].id, id) == 0 && out[i].port == port)
                dup = 1;
        if (dup || n >= max)
            continue;
        struct found_dev f;
        memset(&f, 0, sizeof f);
        strncpy(f.id, id, 8);
        f.id[8] = '\0';
        strncpy(f.type, type, 15);
        f.type[15] = '\0';
        inet_ntop(AF_INET, &src.sin_addr, f.ip, sizeof f.ip);
        f.port = port;
        out[n++] = f;
    }
    close(fd);
    return n;
}

int tcp_request(const char *ip, int port, const char *req,
                char *resp, size_t rsz)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    struct timeval tv = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0) {
        close(fd);
        return -1;
    }
    char full[512];
    snprintf(full, sizeof full, "%s\r\n", req);
    if (send_all(fd, full) < 0) {
        close(fd);
        return -1;
    }
    struct linebuf lb;
    lb_init(&lb);
    char line[512];
    int code = -1;
    int got_line = 0;
    while (!got_line) {
        char buf[2048];
        ssize_t r = recv(fd, buf, sizeof buf, 0);
        if (r <= 0)
            break;
        if (lb_feed(&lb, buf, (size_t)r)) {
            send_all(fd, "413 line too long\r\n");
            break;
        }
        int gl;
        while ((gl = lb_getline(&lb, line, sizeof line)) > 0) {
            /* first reply line is the answer */
            code = atoi(line);
            int i;
            for (i = 0; line[i] && line[i] != ' '; i++)
                ;
            while (line[i] == ' ')
                i++;
            if (line[i])
                snprintf(resp, rsz, "%s", line + i);
            else
                resp[0] = '\0';
            got_line = 1;
            break;
        }
        if (gl < 0) {
            code = 413;
            strncpy(resp, "line too long", rsz - 1);
            resp[rsz - 1] = '\0';
            break;
        }
    }
    close(fd);
    return code;
}

size_t cmd_join(char *dst, size_t sz, const char *devid,
                const char *token, const char *rest)
{
    /* rest = "VERB[ args]" -> "VERB <dev> <token>[ args]" (server order) */
    int vlen = (int)strcspn(rest, " ");
    return (size_t)snprintf(dst, sz, "%.*s %s %s%s", vlen, rest, devid, token,
                            rest + vlen);
}

int info_get(const char *info, const char *key, char *out, size_t sz)
{
    size_t klen = strlen(key);
    const char *p = info;
    while (*p) {
        /* mỗi từ cách nhau bởi dấu cách: chỉ so khớp ở đầu từ */
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            size_t n = strcspn(p + klen + 1, " ");
            if (n >= sz)
                n = sz - 1;
            memcpy(out, p + klen + 1, n);
            out[n] = '\0';
            return 1;
        }
        p += strcspn(p, " ");
        while (*p == ' ')
            p++;
    }
    if (sz)
        out[0] = '\0';
    return 0;
}
