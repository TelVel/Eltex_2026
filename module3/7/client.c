#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#define DEFAULT_PORT 39007

enum { T_JOIN = 1, T_CHAT = 2, T_LEAVE = 3, T_FILE_HEAD = 4, T_FILE_DATA = 5, T_FILE_END = 6 };

typedef struct {
    uint32_t len;
    uint32_t type;
    uint32_t fsize;
    char nick[32];
    char text[512];
} Header;

static volatile sig_atomic_t stop_flag = 0;

static void on_signal(int s) { (void)s; stop_flag = 1; }

static int send_all(int fd, const void *buf, size_t len) {
    const char *p = (const char *)buf;
    while (len > 0) {
        ssize_t n = send(fd, p, len, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static void send_frame(int fd, uint32_t type, uint32_t fsize, const char *nick, const char *text, const void *payload, uint32_t plen) {
    Header h;
    memset(&h, 0, sizeof(h));
    h.len = htonl(plen);
    h.type = htonl(type);
    h.fsize = htonl(fsize);
    snprintf(h.nick, sizeof(h.nick), "%s", nick ? nick : "");
    snprintf(h.text, sizeof(h.text), "%s", text ? text : "");
    send_all(fd, &h, sizeof(h));
    if (plen) send_all(fd, payload, plen);
}

static void ensure_cap(char **buf, size_t *cap, size_t need) {
    if (need <= *cap) return;
    size_t nc = *cap ? *cap : 4096;
    while (nc < need) nc *= 2;
    char *p = realloc(*buf, nc);
    if (!p) { fprintf(stderr, "Ошибка выделения памяти\n"); exit(1); }
    *buf = p;
    *cap = nc;
}

static const char *base_name(const char *path) {
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 4) {
        fprintf(stderr, "Использование: %s <ip сервера> [port] [ник]\n", argv[0]);
        return 1;
    }
    int port = DEFAULT_PORT;
    if (argc >= 3) {
        char *end;
        long p = strtol(argv[2], &end, 10);
        if (*end || p < 1024 || p > 65535) {
            fprintf(stderr, "Некорректный порт\n");
            return 1;
        }
        port = (int)p;
    }
    char nick[32];
    if (argc == 4) snprintf(nick, sizeof(nick), "%s", argv[3]);
    else snprintf(nick, sizeof(nick), "user-%ld", (long)getpid());
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == -1) { perror("socket"); return 1; }
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, argv[1], &addr.sin_addr) != 1) {
        fprintf(stderr, "Некорректный IP-адрес\n");
        close(fd);
        return 1;
    }
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == -1) {
        perror("connect");
        close(fd);
        return 1;
    }
    int connected = 1;
    send_frame(fd, T_JOIN, 0, nick, "подключился к чату", NULL, 0);
    printf("Чат: %s, сервер %s:%d. Команды: /file <путь>, /exit\n", nick, argv[1], port);
    char *in = NULL;
    size_t inlen = 0, incap = 0;
    int filefd = -1;
    uint32_t filerem = 0;
    char filename[528] = "";
    while (!stop_flag) {
        fd_set rset;
        FD_ZERO(&rset);
        FD_SET(fd, &rset);
        FD_SET(STDIN_FILENO, &rset);
        int maxfd = fd > STDIN_FILENO ? fd : STDIN_FILENO;
        int r = select(maxfd + 1, &rset, NULL, NULL, NULL);
        if (r == -1) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }
        if (FD_ISSET(fd, &rset)) {
            char tmp[65536];
            ssize_t n = recv(fd, tmp, sizeof(tmp), 0);
            if (n <= 0) {
                if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) n = 0;
                else {
                    printf("Соединение с сервером потеряно\n");
                    connected = 0;
                    break;
                }
            }
            if (n > 0) {
                ensure_cap(&in, &incap, inlen + (size_t)n);
                memcpy(in + inlen, tmp, (size_t)n);
                inlen += (size_t)n;
                while (inlen >= sizeof(Header)) {
                    Header h;
                    memcpy(&h, in, sizeof(h));
                    uint32_t plen = ntohl(h.len);
                    uint32_t type = ntohl(h.type);
                    uint32_t fsize = ntohl(h.fsize);
                    if (inlen < sizeof(Header) + plen) break;
                    h.nick[sizeof(h.nick) - 1] = '\0';
                    h.text[sizeof(h.text) - 1] = '\0';
                    if (type == T_JOIN) printf("%s %s\n", h.nick, h.text);
                    else if (type == T_CHAT) printf("%s: %s\n", h.nick, h.text);
                    else if (type == T_LEAVE) printf("%s %s\n", h.nick, h.text);
                    else if (type == T_FILE_HEAD) {
                        if (filefd != -1) close(filefd);
                        snprintf(filename, sizeof(filename), "recv_%s", base_name(h.text));
                        filefd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                        filerem = fsize;
                        if (filefd == -1) perror("open");
                        else printf("Получение файла %s (%u байт) от %s\n", h.text, fsize, h.nick);
                    } else if (type == T_FILE_DATA) {
                        if (filefd != -1 && plen) write(filefd, in + sizeof(Header), plen);
                        if (filerem >= plen) filerem -= plen;
                        else filerem = 0;
                    } else if (type == T_FILE_END) {
                        if (filefd != -1) {
                            close(filefd);
                            filefd = -1;
                        }
                        printf("Файл %s получен полностью\n", filename);
                    }
                    memmove(in, in + sizeof(Header) + plen, inlen - sizeof(Header) - plen);
                    inlen -= sizeof(Header) + plen;
                    fflush(stdout);
                }
            }
        }
        if (FD_ISSET(STDIN_FILENO, &rset)) {
            char line[512];
            if (!fgets(line, sizeof(line), stdin)) {
                stop_flag = 1;
                break;
            }
            line[strcspn(line, "\r\n")] = '\0';
            if (!strcmp(line, "/exit")) break;
            if (!strncmp(line, "/file ", 6)) {
                const char *path = line + 6;
                int f = open(path, O_RDONLY);
                if (f == -1) {
                    perror("open");
                    continue;
                }
                off_t sz = lseek(f, 0, SEEK_END);
                lseek(f, 0, SEEK_SET);
                const char *bn = base_name(path);
                send_frame(fd, T_FILE_HEAD, (uint32_t)sz, nick, bn, NULL, 0);
                printf("Отправка файла %s (%ld байт)...\n", bn, (long)sz);
                char chunk[4096];
                ssize_t rd;
                while ((rd = read(f, chunk, sizeof(chunk))) > 0)
                    send_frame(fd, T_FILE_DATA, 0, nick, "", chunk, (uint32_t)rd);
                close(f);
                printf("Файл отправлен\n");
                continue;
            }
            if (line[0]) send_frame(fd, T_CHAT, 0, nick, line, NULL, 0);
        }
    }
    if (connected) send_frame(fd, T_LEAVE, 0, nick, "отключился от чата", NULL, 0);
    if (filefd != -1) close(filefd);
    close(fd);
    free(in);
    printf("Клиент завершен\n");
    return 0;
}
