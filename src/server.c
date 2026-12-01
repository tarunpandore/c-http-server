#define _XOPEN_SOURCE 700

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_PORT 8080
#define DOC_ROOT "./public"
#define REQ_BUF_SIZE 8192
#define FILE_BUF_SIZE 8192

static volatile sig_atomic_t keep_running = 1;
static int listen_fd = -1;

static void handle_signal(int sig) {
    (void)sig;
    keep_running = 0;
    if (listen_fd >= 0) {
        close(listen_fd);
        listen_fd = -1;
    }
}

static const char *get_mime_type(const char *path) {
    const char *ext = strrchr(path, '.');
    if (!ext) return "application/octet-stream";
    if (strcmp(ext, ".html") == 0) return "text/html; charset=utf-8";
    if (strcmp(ext, ".css") == 0) return "text/css; charset=utf-8";
    if (strcmp(ext, ".js") == 0) return "application/javascript; charset=utf-8";
    if (strcmp(ext, ".json") == 0) return "application/json; charset=utf-8";
    if (strcmp(ext, ".txt") == 0) return "text/plain; charset=utf-8";
    if (strcmp(ext, ".svg") == 0) return "image/svg+xml";
    if (strcmp(ext, ".png") == 0) return "image/png";
    return "application/octet-stream";
}

static void log_request(const char *method, const char *path, int status, size_t bytes) {
    time_t now = time(NULL);
    struct tm tm_utc;
    char ts[32];
    gmtime_r(&now, &tm_utc);
    strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%SZ", &tm_utc);
    printf("%s %s %s %d %zu\n", ts, method, path, status, bytes);
    fflush(stdout);
}

static int send_all(int fd, const void *buf, size_t len) {
    const char *p = (const char *)buf;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

static void send_response(int fd, int status, const char *reason, const char *content_type,
                          const void *body, size_t body_len, int head_only) {
    char header[512];
    int hlen = snprintf(header, sizeof(header),
                        "HTTP/1.1 %d %s\r\n"
                        "Content-Type: %s\r\n"
                        "Content-Length: %zu\r\n"
                        "Connection: close\r\n"
                        "\r\n",
                        status, reason, content_type, body_len);
    if (hlen < 0 || (size_t)hlen >= sizeof(header)) return;
    if (send_all(fd, header, (size_t)hlen) < 0) return;
    if (!head_only && body && body_len > 0) {
        send_all(fd, body, body_len);
    }
}

static void send_text_error(int fd, const char *method, const char *path,
                            int status, const char *reason, int head_only) {
    char body[128];
    int blen = snprintf(body, sizeof(body), "%d %s\n", status, reason);
    send_response(fd, status, reason, "text/plain; charset=utf-8", body, (size_t)blen, head_only);
    log_request(method, path, status, (size_t)blen);
}

static void *handle_client(void *arg) {
    int client_fd = *(int *)arg;
    free(arg);

    struct timeval tv = {.tv_sec = 5, .tv_usec = 0};
    setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    char req[REQ_BUF_SIZE];
    ssize_t n = recv(client_fd, req, sizeof(req) - 1, 0);
    if (n <= 0) {
        close(client_fd);
        return NULL;
    }
    req[n] = '\0';

    char method[16] = {0};
    char raw_path[1024] = {0};
    char version[16] = {0};
    if (sscanf(req, "%15s %1023s %15s", method, raw_path, version) != 3) {
        send_text_error(client_fd, "-", "-", 400, "Bad Request", 0);
        close(client_fd);
        return NULL;
    }

    int head_only = (strcmp(method, "HEAD") == 0);
    if (strcmp(method, "GET") != 0 && !head_only) {
        send_text_error(client_fd, method, raw_path, 405, "Method Not Allowed", 0);
        close(client_fd);
        return NULL;
    }

    /* Strip query string if present */
    char *q = strchr(raw_path, '?');
    if (q) *q = '\0';

    if (strcmp(raw_path, "/health") == 0) {
        const char *ok = "{\"status\":\"ok\"}\n";
        size_t len = strlen(ok);
        send_response(client_fd, 200, "OK", "application/json; charset=utf-8", ok, len, head_only);
        log_request(method, raw_path, 200, head_only ? 0 : len);
        close(client_fd);
        return NULL;
    }

    if (strstr(raw_path, "..") != NULL) {
        send_text_error(client_fd, method, raw_path, 403, "Forbidden", head_only);
        close(client_fd);
        return NULL;
    }

    const char *rel = (strcmp(raw_path, "/") == 0) ? "/index.html" : raw_path;
    char full_path[PATH_MAX];
    if (snprintf(full_path, sizeof(full_path), "%s%s", DOC_ROOT, rel) >= (int)sizeof(full_path)) {
        send_text_error(client_fd, method, raw_path, 400, "Bad Request", head_only);
        close(client_fd);
        return NULL;
    }

    char root_real[PATH_MAX];
    char file_real[PATH_MAX];
    if (!realpath(DOC_ROOT, root_real) || !realpath(full_path, file_real)) {
        send_text_error(client_fd, method, raw_path, 404, "Not Found", head_only);
        close(client_fd);
        return NULL;
    }

    size_t root_len = strlen(root_real);
    if (strncmp(file_real, root_real, root_len) != 0 ||
        (file_real[root_len] != '/' && file_real[root_len] != '\0')) {
        send_text_error(client_fd, method, raw_path, 403, "Forbidden", head_only);
        close(client_fd);
        return NULL;
    }

    struct stat st;
    if (stat(file_real, &st) < 0 || !S_ISREG(st.st_mode)) {
        send_text_error(client_fd, method, raw_path, 404, "Not Found", head_only);
        close(client_fd);
        return NULL;
    }

    FILE *fp = fopen(file_real, "rb");
    if (!fp) {
        send_text_error(client_fd, method, raw_path, 500, "Internal Server Error", head_only);
        close(client_fd);
        return NULL;
    }

    size_t size = (size_t)st.st_size;
    send_response(client_fd, 200, "OK", get_mime_type(file_real), NULL, size, 1);

    if (!head_only) {
        char fbuf[FILE_BUF_SIZE];
        size_t r;
        while ((r = fread(fbuf, 1, sizeof(fbuf), fp)) > 0) {
            if (send_all(client_fd, fbuf, r) < 0) break;
        }
    }

    fclose(fp);
    log_request(method, raw_path, 200, head_only ? 0 : size);
    close(client_fd);
    return NULL;
}

int main(int argc, char **argv) {
    int port = DEFAULT_PORT;
    const char *env_port = getenv("PORT");
    if (argc > 1) {
        port = atoi(argv[1]);
    } else if (env_port) {
        port = atoi(env_port);
    }
    if (port <= 0 || port > 65535) {
        fprintf(stderr, "Invalid port: %d\n", port);
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa = {0};
    sa.sa_handler = handle_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("socket");
        return 1;
    }

    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);

    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(listen_fd);
        return 1;
    }

    if (listen(listen_fd, 64) < 0) {
        perror("listen");
        close(listen_fd);
        return 1;
    }

    printf("c-http-server listening on 0.0.0.0:%d\n", port);
    fflush(stdout);

    while (keep_running) {
        int cfd = accept(listen_fd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR || !keep_running) break;
            continue;
        }

        int *pfd = malloc(sizeof(int));
        if (!pfd) {
            close(cfd);
            continue;
        }
        *pfd = cfd;

        pthread_t tid;
        if (pthread_create(&tid, NULL, handle_client, pfd) != 0) {
            free(pfd);
            close(cfd);
            continue;
        }
        pthread_detach(tid);
    }

    if (listen_fd >= 0) close(listen_fd);
    printf("c-http-server shut down cleanly\n");
    return 0;
}
