// Exercise the real protocol with deterministic control-socket failures.
#include "mod_ftp_protocol.c"
#include <assert.h>
#include <signal.h>

static int fault, calls, recv_fault, poll_fault, name_fault, failed_name_fd;
static int busy_ports, bind_calls, listen_busy, last_bind_fd;
int __real_bind(int, const struct sockaddr *, socklen_t);
int __real_listen(int, int);
int __wrap_bind(int fd, const struct sockaddr *addr, socklen_t len) {
    ++bind_calls; last_bind_fd = fd;
    if (busy_ports) { --busy_ports; errno = EADDRINUSE; return -1; }
    return __real_bind(fd, addr, len);
}
int __wrap_listen(int fd, int backlog) {
    if (listen_busy) { listen_busy = 0; errno = EADDRINUSE; return -1; }
    return __real_listen(fd, backlog);
}
ssize_t __real_send(int, const void *, size_t, int);
ssize_t __real_recv(int, void *, size_t, int);
int __real_poll(struct pollfd *, nfds_t, int);
int __real_getsockname(int, struct sockaddr *, socklen_t *);
ssize_t __wrap_send(int fd, const void *buf, size_t size, int flags) {
    assert(fd > 0 && size && size <= FTP_SENDBUF_SIZE);
    ++calls;
    if (fault == 1) { errno = ECONNRESET; return -1; }
    if (fault == 4) return 0;
    if (fault == 5 || ((fault == 2 || fault == 3) && calls % 3 == 1)) {
        errno = fault == 3 ? EINTR : EAGAIN; return -1;
    }
    if (fault == 2 || fault == 3) {
        const struct FtpSession *s = &g_ftp.sessions[0];
        assert((const char *)buf >= s->send_buf && (const char *)buf + size <= s->send_buf + sizeof(s->send_buf));
        if (size > 3) size = 3;
    }
    return __real_send(fd, buf, size, flags);
}
ssize_t __wrap_recv(int fd, void *buf, size_t size, int flags) {
    if (recv_fault) { errno = recv_fault; recv_fault = 0; return -1; }
    return __real_recv(fd, buf, size, flags);
}
int __wrap_poll(struct pollfd *fds, nfds_t n, int timeout) {
    if (poll_fault) { poll_fault = 0; errno = EINTR; return -1; }
    return __real_poll(fds, n, timeout);
}
int __wrap_getsockname(int fd, struct sockaddr *addr, socklen_t *len) {
    if (name_fault) { name_fault = 0; failed_name_fd = fd; errno = EIO; return -1; }
    return __real_getsockname(fd, addr, len);
}
static struct FtpSession *open_pair(int pair[2]) {
    assert(!g_ftp.session_count);
    memset(&g_ftp, 0, sizeof(g_ftp)); fault = calls = 0;
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    struct FtpSession *s = &g_ftp.sessions[0];
    s->control_sock.s = pair[0]; s->state = FTP_SESSION_STATE_POLLIN;
    s->control_sockaddr = (struct sockaddr_in){.sin_family=AF_INET, .sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    s->auth_mode = FTP_AUTH_MODE_VALID; strcpy(s->pwd.s, "/"); g_ftp.session_count = 1;
    ftp_set_server_socket_options(&s->control_sock);
    return s;
}
static void input_bytes(int fd, const void *bytes, size_t size) {
    const char *p = bytes;
    while (size) { ssize_t n = write(fd, p, size); assert(n > 0); p += n; size -= n; }
}
static void input(int fd, const char *request) { input_bytes(fd, request, strlen(request)); }
static void replies_at(struct FtpSession *s, int line) {
    for (unsigned i = 0; i < 10000 && s->state == FTP_SESSION_STATE_POLLOUT; ++i) {
        ftp_session_send(s);
        ftp_session_commands(s);
    }
    if (s->state != FTP_SESSION_STATE_POLLIN || s->send_buf_size) fprintf(stderr, "reply at line %d: state=%d remaining=%zu buffered=%zu calls=%d fault=%d\n", line, s->state, s->send_buf_size, s->cmd_buf_size, calls, fault);
    assert(s->state == FTP_SESSION_STATE_POLLIN && !s->send_buf_size);
}
#define replies(s) replies_at(s, __LINE__)
static void expect(int fd, const char *expected) {
    char response[4096] = {0}; size_t have = 0, length = strlen(expected);
    assert(length < sizeof response);
    // Deliberately receive at most seven bytes: a TCP reply is not a recv boundary.
    while (have < length) {
        size_t want = length - have; if (want > 7) want = 7;
        ssize_t n = recv(fd, response + have, want, MSG_DONTWAIT);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd input = {.fd=fd, .events=POLLIN};
            assert(poll(&input, 1, 2000) == 1); continue;
        }
        assert(n > 0); have += n;
    }
    if (strcmp(response, expected)) fprintf(stderr, "got: %s\nwant: %s\n", response, expected);
    assert(!strcmp(response, expected));
    char extra; ssize_t n = recv(fd, &extra, 1, MSG_DONTWAIT);
    assert(n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK));
}
static void close_pair(struct FtpSession *s, int pair[2]) {
    ftp_session_close(s); close(pair[1]); assert(!g_ftp.session_count);
}
static void data_pair(struct FtpSession *s, int pair[2]) {
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    s->data_sock.s = pair[0]; s->data_connection = FTP_DATA_CONNECTION_ACTIVE;
    s->transfer.mode = FTP_TRANSFER_MODE_STOR;
}
static void real_loop(void) {
    struct FtpSrvConfig cfg = {.no_login=true, .bind_ipv4=htonl(INADDR_LOOPBACK)};
    for (int round = 0; round < 2; ++round) {
        assert(!ftpsrv_init(&cfg));
        struct sockaddr_in addr; socklen_t length = sizeof addr;
        assert(!getsockname(g_ftp.server_sock.s, (struct sockaddr *)&addr, &length));
        poll_fault = 1; assert(ftpsrv_loop(0) == FTP_API_LOOP_ERROR_OK);
        for (int failure = 0; failure < 3; ++failure) {
            int fd = socket(AF_INET, SOCK_STREAM, 0); assert(fd > 0);
            assert(!connect(fd, (struct sockaddr *)&addr, sizeof addr));
            // Failed getsockname must close only the new socket and send nothing.
            int before = calls; name_fault = failure == 0;
            assert(ftpsrv_loop(10) == FTP_API_LOOP_ERROR_OK);
            if (!failure) { assert(!g_ftp.session_count && calls == before); close(fd); continue; }
            expect(fd, "220 Service ready for new user.\r\n");
            if (failure == 1) {
                fault = 1; input(fd, "GET / HTTP/1.1\r\n\r\n");
                assert(ftpsrv_loop(10) == FTP_API_LOOP_ERROR_OK);
                assert(!g_ftp.session_count); fault = 0; close(fd);
            } else {
                // The actual POLLOUT loop must resume already-buffered commands.
                fault = 2; calls = 0; input(fd, "NOOP\r\nPWD\r\n");
                for (int i = 0; i < 200; ++i) assert(ftpsrv_loop(1) == FTP_API_LOOP_ERROR_OK);
                fault = 0; expect(fd, "200 Command okay.\r\n257 \"/\" opened.\r\n");
                ftpsrv_exit(); assert(!g_ftp.session_count && !g_ftp.initialised);
                char c; assert(recv(fd, &c, 1, 0) == 0); close(fd);
            }
        }
        ftpsrv_exit();
    }
}
int main(void) {
    int pair[2], data[2]; struct FtpSession *s;
    const char *http = "GET / HTTP/1.1\r\nHost: 10.42.0.20:1425\r\nConnection: close\r\n\r\n";
    s = open_pair(pair); fault = 1; input(pair[1], http); ftp_session_poll(s);
    assert(s->state == FTP_SESSION_STATE_NONE && !g_ftp.session_count); close(pair[1]);
    for (int kind = 2; kind <= 3; ++kind) {
        s = open_pair(pair); fault = kind;
        input(pair[1], "NOOP\r\nPWD\r\n"); ftp_session_poll(s);
        assert(s->state == FTP_SESSION_STATE_POLLOUT && s->cmd_buf_size == 5);
        replies(s); assert(!s->cmd_buf_size);
        expect(pair[1], "200 Command okay.\r\n257 \"/\" opened.\r\n"); close_pair(s, pair);
        // ABOR emits two replies from a single command; neither may overwrite the other.
        s = open_pair(pair); fault = kind; data_pair(s, data);
        input(pair[1], "ABOR\r\nNOOP\r\n"); ftp_session_poll(s); replies(s);
        expect(pair[1], "426 Connection closed; transfer aborted.\r\n226 Closing data connection.\r\n200 Command okay.\r\n");
        close(data[1]); close_pair(s, pair);
    }
    // Failed first ABOR reply must not resurrect a session or send on descriptor zero.
    s = open_pair(pair); fault = 1; data_pair(s, data); input(pair[1], "ABOR\r\n"); ftp_session_poll(s);
    assert(s->state == FTP_SESSION_STATE_NONE && !g_ftp.session_count && calls == 1);
    close(data[1]); close(pair[1]);
    s = open_pair(pair); fault = 1; ftp_data_open(s, FTP_TRANSFER_MODE_STOR);
    assert(s->state == FTP_SESSION_STATE_NONE && s->transfer.mode == FTP_TRANSFER_MODE_NONE && calls == 1); close(pair[1]);
    s = open_pair(pair); fault = 4; input(pair[1], "NOOP\r\n"); ftp_session_poll(s);
    assert(s->state == FTP_SESSION_STATE_NONE); close(pair[1]);
    // Busy ports at bind and listen must not force a control reconnect or an unbounded retry.
    s = open_pair(pair); busy_ports = 32; bind_calls = 0;
    input(pair[1], "PASV\r\nNOOP\r\n"); ftp_session_poll(s); replies(s);
    expect(pair[1], "425 Cannot open passive data connection.\r\n200 Command okay.\r\n");
    assert(bind_calls == 16 && s->data_connection == FTP_DATA_CONNECTION_NONE);
    assert(last_bind_fd > 0 && fcntl(last_bind_fd, F_GETFD) == -1 && errno == EBADF);
    busy_ports = 2; listen_busy = 1; bind_calls = 0;
    input(pair[1], "PASV\r\n"); ftp_session_poll(s); replies(s);
    assert(bind_calls >= 4 && bind_calls <= 16 && s->data_connection == FTP_DATA_CONNECTION_PASSIVE);
    const unsigned port = ntohs(s->pasv_sockaddr.sin_port);
    char passive[100]; assert(port >= 49152);
    snprintf(passive, sizeof passive, "227 Entering Passive Mode (127,0,0,1,%u,%u)\r\n", port >> 8, port & 255);
    expect(pair[1], passive);
    int client = socket(AF_INET, SOCK_STREAM, 0); assert(client > 0);
    assert(!connect(client, (struct sockaddr *)&s->pasv_sockaddr, sizeof(s->pasv_sockaddr)));
    close(client); close_pair(s, pair);
    assert(fcntl(last_bind_fd, F_GETFD) == -1 && errno == EBADF);
    // A PASV setup error followed by a disconnected client must also close its listener.
    s = open_pair(pair); fault = 1; name_fault = 1; failed_name_fd = -1;
    input(pair[1], "PASV\r\n"); ftp_session_poll(s);
    assert(s->state == FTP_SESSION_STATE_NONE && !g_ftp.session_count);
    assert(failed_name_fd > 0 && fcntl(failed_name_fd, F_GETFD) == -1 && errno == EBADF); close(pair[1]);
    signal(SIGPIPE, SIG_DFL); s = open_pair(pair); close(pair[1]);
    ftp_client_msg(s, 500, "Disconnected"); assert(s->state == FTP_SESSION_STATE_NONE);
    s = open_pair(pair); input(pair[1], http); ftp_session_poll(s); replies(s);
    expect(pair[1], "500 Syntax error, command \"GET\" unrecognized.\r\n500 Syntax error, command unrecognized.\r\n500 Syntax error, command unrecognized.\r\n500 Syntax error, command unrecognized.\r\n");
    input(pair[1], "NO"); recv_fault = EINTR; ftp_session_poll(s); assert(!s->cmd_buf_size);
    recv_fault = EAGAIN; ftp_session_poll(s); assert(!s->cmd_buf_size);
    ftp_session_poll(s); assert(s->cmd_buf_size == 2);
    input(pair[1], "OP\r"); ftp_session_poll(s); assert(s->cmd_buf_size == 5);
    input(pair[1], "\nP"); ftp_session_poll(s); replies(s); assert(s->cmd_buf_size == 1);
    expect(pair[1], "200 Command okay.\r\n");
    input(pair[1], "WD\r\n"); ftp_session_poll(s); replies(s);
    expect(pair[1], "257 \"/\" opened.\r\n");
    const char malformed[] = "NOOP\0suffix\r\nNOOPX\r\n NOOP\r\nNOOP\t\r\n\r\nnoop\r\n";
    input_bytes(pair[1], malformed, sizeof malformed-1); ftp_session_poll(s); replies(s);
    expect(pair[1], "500 Syntax error, command unrecognized.\r\n500 Syntax error, command unrecognized.\r\n500 Syntax error, command unrecognized.\r\n500 Syntax error, command unrecognized.\r\n500 Syntax error, command unrecognized.\r\n200 Command okay.\r\n");
    // A maximum-size complete command is safe; a full unterminated line closes.
    char huge[FTP_CMDBUF_SIZE]; memset(huge, 'X', sizeof huge); memcpy(huge,"NOOP ",5);
    huge[sizeof huge-2]='\r'; huge[sizeof huge-1]='\n';
    input_bytes(pair[1], huge, sizeof huge); ftp_session_poll(s); replies(s);
    expect(pair[1], "200 Command okay.\r\n");
    memset(huge, 'X', sizeof huge); input_bytes(pair[1], huge, sizeof huge);
    input(pair[1], "NOOP\r\n"); ftp_session_poll(s);
    assert(s->state == FTP_SESSION_STATE_NONE); close(pair[1]);
    // Bounded queued replies fail closed without overflowing when a peer never reads.
    s = open_pair(pair); fault = 5;
    for (int i = 0; i < 100 && s->state != FTP_SESSION_STATE_NONE; ++i) ftp_client_msg(s, 200, "Command okay.");
    assert(s->state == FTP_SESSION_STATE_NONE && !g_ftp.session_count); close(pair[1]); fault = 0;
    real_loop();
    puts("FTP protocol: disconnects, HTTP, partial/multiple replies, EINTR/EAGAIN send/recv/poll, busy passive ports, listener cleanup, SIGPIPE, malformed/fragmented/long commands, reconnect and same-process restart passed.");
}
