// SPDX-License-Identifier: GPL-2.0-or-later
// Read-only NXN1 client, compatible with the upstream pc_switch.cpp and the
// nx2-usb-romfs reference server. All wire integers are little endian.
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "pc_reader.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#ifndef IZ_PC_TIMEOUT_MS
#define IZ_PC_TIMEOUT_MS 5000
#endif
// A validated reply body may take longer than a silent peer. Bound each
// READ or LIST response from the start of its request, even with progress.
#define PC_RESPONSE_TIMEOUT_MS (6 * IZ_PC_TIMEOUT_MS)
enum { PC_PORT = 28380, PC_OPEN = 1, PC_READ = 2, PC_LIST = 3, PIECE = 256 * 1024, LIST_CAP = 4 * 1024 * 1024 };
static uint64_t little(const unsigned char *p, size_t bytes) {
    uint64_t n = 0;
    while (bytes)
        n = (n << 8) | p[--bytes];
    return n;
}
static void pack(unsigned char *p, uint64_t n, size_t bytes) {
    for (size_t i = 0; i < bytes; ++i, n >>= 8)
        p[i] = (unsigned char)n;
}
static int64_t now_ms(void) {
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time)) return -1;
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}
static int readiness(const IzPcReader *reader, int fd, short events, int64_t deadline) {
    struct pollfd descriptor = {.fd = fd, .events = events};
    for (;;) {
        if (reader->cancel && reader->cancel(reader->user)) return ECANCELED;
        int64_t now = now_ms();
        if (now < 0) return EIO;
        if (now >= deadline) return ETIMEDOUT;
        int wait = (int)(deadline - now);
        if (reader->cancel && wait > 50) wait = 50;
        int rc = poll(&descriptor, 1, wait);
        if (!rc) continue;
        if (rc > 0) return (descriptor.revents & events) ? 0 : ECONNRESET;
        if (errno != EINTR) return errno;
    }
}
static bool local_address(struct in_addr address) {
    const uint32_t ip = ntohl(address.s_addr);
    return ip >> 24 == 10 || ip >> 16 == 0xc0a8 || ip >> 20 == 0xac1;
}
static int parse_host(const char *text, struct sockaddr_in *address) {
    if (!text || strnlen(text, IZ_PC_HOST_CAP) >= IZ_PC_HOST_CAP) return EINVAL;
    char host[IZ_PC_HOST_CAP];
    strcpy(host, text);
    unsigned port = PC_PORT;
    char *value = strchr(host, ':');
    if (value) {
        *value++ = 0;
        port = 0;
        while (*value) {
            if (*value < '0' || *value > '9') return EINVAL;
            port = port * 10u + (unsigned)(*value++ - '0');
            if (port > 65535) return EINVAL;
        }
        if (!port) return EINVAL;
    }
    *address = (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons(port)};
    return inet_pton(AF_INET, host, &address->sin_addr) == 1 && local_address(address->sin_addr) ? 0 : EINVAL;
}
int iz_pc_endpoint(const char *text, char canonical[IZ_PC_HOST_CAP]) {
    if (!canonical) return EINVAL;
    struct sockaddr_in addr;
    int rc = parse_host(text, &addr);
    canonical[0] = 0;
    if (rc) return rc;
    char ip[INET_ADDRSTRLEN];
    if (!inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof ip)) return EINVAL;
    int n = snprintf(canonical, IZ_PC_HOST_CAP, "%s:%u", ip, (unsigned)ntohs(addr.sin_port));
    return n > 0 && n < IZ_PC_HOST_CAP ? 0 : EINVAL;
}
static int nonblocking(int fd) {
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) return errno;
    return 0;
}
void iz_pc_close(IzPcReader *reader) {
    if (reader->fd >= 0) close(reader->fd);
    reader->fd = -1;
    reader->window = reader->fast_reads = 0;
    reader->file_open = false;
    reader->size = 0;
}
static int drop(IzPcReader *reader, int error) {
    iz_pc_close(reader);
    return error;
}
int iz_pc_connect(IzPcReader *reader, const char *host) {
    iz_pc_close(reader);
    struct sockaddr_in to;
    int rc = parse_host(host, &to);
    if (rc) return rc;
    reader->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (reader->fd < 0) return errno;
    rc = nonblocking(reader->fd);
    if (rc) return drop(reader, rc);
    if (!connect(reader->fd, (struct sockaddr *)&to, sizeof to)) return 0;
    if (errno != EINPROGRESS && errno != EINTR) return drop(reader, errno);
    rc = readiness(reader, reader->fd, POLLOUT, now_ms() + IZ_PC_TIMEOUT_MS);
    if (rc) return drop(reader, rc);
    socklen_t len = sizeof rc;
    if (getsockopt(reader->fd, SOL_SOCKET, SO_ERROR, &rc, &len)) return drop(reader, errno);
    return rc ? drop(reader, rc) : 0;
}
int iz_pc_discover_for_reader(const IzPcReader *reader, char host[IZ_PC_HOST_CAP]) {
    host[0] = 0;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return errno;
    int on = 1, rc = nonblocking(fd);
    if (!rc && setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof on)) rc = errno;
    const struct sockaddr_in to = {
        .sin_family = AF_INET, .sin_port = htons(PC_PORT), .sin_addr = {htonl(INADDR_BROADCAST)}};
    for (unsigned attempt = 0; !rc && attempt < 3; ++attempt) {
        const int64_t deadline = now_ms() + 600;
        ssize_t sent = sendto(fd, "NXN1?", 5, 0, (const struct sockaddr *)&to, sizeof to);
        if (sent != 5) {
            rc = sent < 0 ? errno : EIO;
            break;
        }
        for (;;) {
            rc = readiness(reader, fd, POLLIN, deadline);
            if (rc) break;
            unsigned char answer[8];
            struct sockaddr_in peer;
            socklen_t length = sizeof peer;
            ssize_t n = recvfrom(fd, answer, sizeof answer, 0, (struct sockaddr *)&peer, &length);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
                rc = errno;
                break;
            }
            if (length != sizeof peer || peer.sin_family != AF_INET || !local_address(peer.sin_addr) || n != 7 ||
                memcmp(answer, "NXN1!", 5) || !little(answer + 5, 2))
                continue;
            char ip[INET_ADDRSTRLEN];
            if (!inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof ip)) continue;
            snprintf(host, IZ_PC_HOST_CAP, "%s:%u", ip, (unsigned)little(answer + 5, 2));
            break;
        }
        if (*host || rc != ETIMEDOUT) break;
        if (attempt < 2) rc = 0;
    }
    close(fd);
    return rc;
}
int iz_pc_discover(char host[IZ_PC_HOST_CAP]) {
    const IzPcReader reader = IZ_PC_READER_INIT;
    return iz_pc_discover_for_reader(&reader, host);
}
static int exact(const IzPcReader *reader, const void *input, void *output, size_t n, int64_t deadline) {
    const unsigned char *send_at = input;
    unsigned char *receive_at = output;
    int64_t last_progress = now_ms();
    while (n) {
        if (last_progress < 0) return EIO;
        const int64_t idle_deadline = last_progress + IZ_PC_TIMEOUT_MS;
        const int64_t until = idle_deadline < deadline ? idle_deadline : deadline;
        int rc = readiness(reader, reader->fd, send_at ? POLLOUT : POLLIN, until);
        if (rc) return rc;
        ssize_t moved = send_at ? send(reader->fd, send_at, n, MSG_NOSIGNAL) : recv(reader->fd, receive_at, n, 0);
        if (moved < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
            return errno;
        }
        if (!moved) return ECONNRESET;
        if (send_at)
            send_at += moved;
        else
            receive_at += moved;
        n -= (size_t)moved;
        if (n) last_progress = now_ms();
    }
    return 0;
}
static int request(IzPcReader *reader, unsigned op, uint64_t offset, uint32_t size, const char *path,
                   uint64_t *reply_size, int64_t deadline) {
    if (reader->fd < 0) return ENOTCONN;
    // Submit the frame in one write. A second short write can wait for a delayed ACK.
    unsigned char head[24+IZ_PC_PATH_MAX], reply[16];
    memcpy(head,"NXN1",4);
    memset(head+20,0,4);
    pack(head + 4, op, 4);
    pack(head + 8, offset, 8);
    pack(head + 16, size, 4);
    if (path && size>IZ_PC_PATH_MAX) return EINVAL;
    if (path) memcpy(head+24,path,size);
    int rc = exact(reader, head, NULL, 24+(path ? size : 0), deadline);
    if (!rc) rc = exact(reader, NULL, reply, sizeof reply, deadline);
    if (rc) return drop(reader, rc);
    if (memcmp(reply, "NXN1", 4)) return drop(reader, EPROTO);
    uint32_t status = (uint32_t)little(reply + 4, 4);
    *reply_size = little(reply + 8, 8);
    if (status > 3 || (status && *reply_size)) return drop(reader, EPROTO);
    return status == 2 ? ENOENT : status == 3 ? EIO : status ? EINVAL : 0;
}
// Names subsequently used on the SD card must be valid ordinary components.
static bool component(const char *text, size_t n) {
    if (!n || n > 255 || text[n - 1] == '.' || text[n - 1] == ' ') return false;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c < 32 || c == 127 || strchr("/\\:*?\"<>|", c)) return false;
    }
    return true;
}
static size_t path_size(const char *path) {
    if (!path || *path != '/') return 0;
    size_t n = strnlen(path, IZ_PC_PATH_MAX + 1);
    if (n > IZ_PC_PATH_MAX) return 0;
    for (size_t start = 1; start < n;) {
        size_t end = start;
        while (end < n && path[end] != '/')
            ++end;
        if (!component(path + start, end - start) || end + 1 == n) return 0;
        start = end + 1;
    }
    return n;
}
int iz_pc_open(IzPcReader *reader, const char *path, uint64_t *size) {
    reader->file_open = false;
    reader->size = *size = 0;
    size_t n = path_size(path);
    if (n <= 1) return EINVAL;
    int rc = request(reader, PC_OPEN, 0, (uint32_t)n, path, size, now_ms() + IZ_PC_TIMEOUT_MS);
    if (!rc && *size > INT64_MAX) {
        *size = 0;
        return drop(reader, EOVERFLOW);
    }
    if (!rc) {
        reader->size = *size;
        reader->file_open = true;
    }
    return rc;
}
int iz_pc_read(IzPcReader *reader, uint64_t offset, void *out, size_t size) {
    if (!reader->file_open) return EBADF;
    if ((!out && size) || offset > reader->size || size > reader->size - offset) return EINVAL;
    unsigned char *at = out;
    if (!reader->window) reader->window=PIECE;
    while (size) {
        uint32_t n = size > reader->window ? reader->window : (uint32_t)size;
        const int64_t start = now_ms();
        uint64_t received;
        int rc = request(reader, PC_READ, offset, n, NULL, &received, start + IZ_PC_TIMEOUT_MS);
        if (rc) return rc;
        if (received != n) return drop(reader, EPROTO);
        rc = exact(reader, NULL, at, n, start + PC_RESPONSE_TIMEOUT_MS);
        if (rc) return drop(reader, rc);
        // Never probe with extra reads. Reduce the next slice after a long
        // transfer, then grow cautiously once the link recovers.
        if (n==reader->window) {
            int64_t ms=now_ms()-start;
            if (ms>=250 && reader->window>64*1024) {
                reader->window/=2;
                reader->fast_reads=0;
            } else if (ms>=0 && ms<=60 && reader->window<PIECE) {
                if (++reader->fast_reads==4) {
                    reader->window*=2;
                    reader->fast_reads=0;
                }
            } else reader->fast_reads=0;
        }
        size -= n;
        at += n;
        offset += n;
    }
    return 0;
}
static int parse_listing(char *text, size_t size, IzPcEntry visit, void *context) {
    char *limit = text + size;
    for (char *line = text; line < limit;) {
        char *end = memchr(line, '\n', (size_t)(limit - line));
        if (!end) end = limit;
        bool directory = *line == 'D';
        if (end - line < 3 || (!directory && *line != 'F') || line[1] != ' ') return EPROTO;
        char *name = line + 2;
        uint64_t bytes = 0;
        if (!directory) {
            if (*name < '0' || *name > '9') return EPROTO;
            while (name < end && *name >= '0' && *name <= '9') {
                unsigned digit = *name++ - '0';
                if (bytes > ((uint64_t)INT64_MAX - digit) / 10) return EOVERFLOW;
                bytes = bytes * 10 + digit;
            }
            if (name == end || *name++ != ' ') return EPROTO;
        }
        if (!component(name, (size_t)(end - name))) return EPROTO;
        if (visit) {
            // Writable trailing NUL space is included in the caller's allocation.
            *end = 0;
            if (!visit(name, directory, bytes, context)) return ECANCELED;
        }
        if (end == limit) break;
        line = end + 1;
    }
    return 0;
}
int iz_pc_list(IzPcReader *reader, const char *path, IzPcEntry visit, void *context) {
    size_t n = path_size(path);
    if (!n || !visit) return EINVAL;
    const int64_t start = now_ms();
    uint64_t bytes;
    int rc = request(reader, PC_LIST, 0, (uint32_t)n, path, &bytes, start + IZ_PC_TIMEOUT_MS);
    if (rc) return rc;
    if (bytes > LIST_CAP) return drop(reader, EFBIG);
    if (!bytes) return 0;
    char *text = malloc((size_t)bytes + 1);
    if (!text) return drop(reader, ENOMEM);
    rc = exact(reader, NULL, text, (size_t)bytes, start + PC_RESPONSE_TIMEOUT_MS);
    if (!rc) rc = parse_listing(text, (size_t)bytes, NULL, NULL);
    if (rc)
        drop(reader, rc);
    else
        rc = parse_listing(text, (size_t)bytes, visit, context);
    free(text);
    return rc;
}
