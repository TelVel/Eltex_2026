#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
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

typedef struct Client {
    int fd;
    int closing;
    int bye;
    uint32_t filerem;
    char nick[32];
    char *in;
    size_t inlen;
    size_t incap;
    char *out;
    size_t outlen;
    size_t outcap;
    struct Client *next;
} Client;

static volatile sig_atomic_t stop_flag = 0;
static int epfd = -1;
static Client *clients = NULL;

static void on_signal(int s) { (void)s; stop_flag = 1; }

static void ensure_cap(char **buf, size_t *cap, size_t need) {
    if (need <= *cap) return;
    size_t nc = *cap ? *cap : 4096;
    while (nc < need) nc *= 2;
    char *p = realloc(*buf, nc);
    if (!p) { fprintf(stderr, "Ошибка выделения памяти\n"); exit(1); }
    *buf = p;
    *cap = nc;
}

static void enqueue(Client *c, const void *data, size_t len) {
    ensure_cap(&c->out, &c->outcap, c->outlen + len);
    memcpy(c->out + c->outlen, data, len);
    c->outlen += len;
}

static void rearm(Client *c) {
    struct epoll_event ev;
    ev.events = EPOLLIN | (c->outlen ? EPOLLOUT : 0);
    ev.data.ptr = c;
    epoll_ctl(epfd, EPOLL_CTL_MOD, c->fd, &ev);
}

static void send_frame(Client *c, uint32_t type, uint32_t fsize, const char *nick, const char *text, const void *payload, uint32_t plen) {
    Header h;
    memset(&h, 0, sizeof(h));
    h.len = htonl(plen);
    h.type = htonl(type);
    h.fsize = htonl(fsize);
    snprintf(h.nick, sizeof(h.nick), "%s", nick ? nick : "");
    snprintf(h.text, sizeof(h.text), "%s", text ? text : "");
    enqueue(c, &h, sizeof(h));
    if (plen) enqueue(c, payload, plen);
    rearm(c);
}

static void broadcast(Client *from, uint32_t type, uint32_t fsize, const char *nick, const char *text, const void *payload, uint32_t plen) {
    for (Client *c = clients; c; c = c->next)
        if (c != from) send_frame(c, type, fsize, nick, text, payload, plen);
}

static void process_input(Client *c) {
    while (1) {
        if (c->filerem > 0) {
            if (!c->inlen) return;
            size_t chunk = c->inlen;
            if (chunk > 4096) chunk = 4096;
            if ((uint32_t)chunk > c->filerem) chunk = c->filerem;
            broadcast(c, T_FILE_DATA, 0, c->nick, "", c->in, (uint32_t)chunk);
            c->filerem -= (uint32_t)chunk;
            memmove(c->in, c->in + chunk, c->inlen - chunk);
            c->inlen -= chunk;
            if (c->filerem == 0) broadcast(c, T_FILE_END, 0, c->nick, "файл передан", NULL, 0);
            continue;
        }
        if (c->inlen < sizeof(Header)) return;
        Header h;
        memcpy(&h, c->in, sizeof(h));
        uint32_t plen = ntohl(h.len);
        uint32_t type = ntohl(h.type);
        uint32_t fsize = ntohl(h.fsize);
        if (c->inlen < sizeof(Header) + plen) return;
        if (type == T_JOIN) {
            snprintf(c->nick, sizeof(c->nick), "%s", h.nick);
            broadcast(c, T_JOIN, 0, c->nick, h.text, NULL, 0);
        } else if (type == T_CHAT) {
            broadcast(c, T_CHAT, 0, h.nick, h.text, NULL, 0);
        } else if (type == T_FILE_HEAD) {
            broadcast(c, T_FILE_HEAD, fsize, h.nick, h.text, NULL, 0);
            c->filerem = fsize;
        } else if (type == T_LEAVE) {
            broadcast(c, T_LEAVE, 0, h.nick, h.text, NULL, 0);
            c->bye = 1;
            c->closing = 1;
        } else {
            c->closing = 1;
        }
        memmove(c->in, c->in + sizeof(Header) + plen, c->inlen - sizeof(Header) - plen);
        c->inlen -= sizeof(Header) + plen;
        if (c->closing) return;
    }
}

static void flush_out(Client *c) {
    while (c->outlen > 0) {
        ssize_t n = write(c->fd, c->out, c->outlen);
        if (n > 0) {
            memmove(c->out, c->out + (size_t)n, c->outlen - (size_t)n);
            c->outlen -= (size_t)n;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            c->closing = 1;
            c->outlen = 0;
            break;
        }
    }
}

static void remove_client(Client *c) {
    Client **pp = &clients;
    while (*pp && *pp != c) pp = &(*pp)->next;
    if (*pp) *pp = c->next;
    epoll_ctl(epfd, EPOLL_CTL_DEL, c->fd, NULL);
    close(c->fd);
    free(c->in);
    free(c->out);
    free(c);
}

int main(int argc, char **argv) {
    int port = DEFAULT_PORT;
    if (argc > 2) {
        fprintf(stderr, "Использование: %s [port]\n", argv[0]);
        return 1;
    }
    if (argc == 2) {
        char *end;
        long p = strtol(argv[1], &end, 10);
        if (*end || p < 1024 || p > 65535) {
            fprintf(stderr, "Некорректный порт\n");
            return 1;
        }
        port = (int)p;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd == -1) { perror("socket"); return 1; }
    int yes = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) == -1) { perror("bind"); close(lfd); return 1; }
    if (listen(lfd, 16) == -1) { perror("listen"); close(lfd); return 1; }
    fcntl(lfd, F_SETFL, fcntl(lfd, F_GETFL, 0) | O_NONBLOCK);
    epfd = epoll_create1(0);
    if (epfd == -1) { perror("epoll_create1"); close(lfd); return 1; }
    struct epoll_event lev;
    lev.events = EPOLLIN;
    lev.data.ptr = &lfd;
    epoll_ctl(epfd, EPOLL_CTL_ADD, lfd, &lev);
    printf("TCP-сервер чата запущен на порту %d\n", port);
    fflush(stdout);
    struct epoll_event evs[64];
    while (!stop_flag) {
        int n = epoll_wait(epfd, evs, 64, -1);
        if (n < 0) {
            if (errno == EINTR) break;
            perror("epoll_wait");
            break;
        }
        for (int i = 0; i < n; i++) {
            if (evs[i].data.ptr == &lfd) {
                while (1) {
                    struct sockaddr_in a;
                    socklen_t alen = sizeof(a);
                    int fd = accept(lfd, (struct sockaddr *)&a, &alen);
                    if (fd < 0) break;
                    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
                    Client *c = calloc(1, sizeof(Client));
                    if (!c) { close(fd); continue; }
                    c->fd = fd;
                    c->next = clients;
                    clients = c;
                    struct epoll_event cev;
                    cev.events = EPOLLIN;
                    cev.data.ptr = c;
                    epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &cev);
                    char ip[INET_ADDRSTRLEN];
                    inet_ntop(AF_INET, &a.sin_addr, ip, sizeof(ip));
                    printf("Новое подключение: %s\n", ip);
                    fflush(stdout);
                }
            } else {
                Client *c = (Client *)evs[i].data.ptr;
                if (evs[i].events & (EPOLLHUP | EPOLLERR)) {
                    if (!c->bye && c->nick[0]) broadcast(c, T_LEAVE, 0, c->nick, "отключился", NULL, 0);
                    c->bye = 1;
                    c->closing = 1;
                    c->outlen = 0;
                }
                if (!c->closing && (evs[i].events & EPOLLIN)) {
                    char tmp[65536];
                    ssize_t nrd = read(c->fd, tmp, sizeof(tmp));
                    if (nrd > 0) {
                        ensure_cap(&c->in, &c->incap, c->inlen + (size_t)nrd);
                        memcpy(c->in + c->inlen, tmp, (size_t)nrd);
                        c->inlen += (size_t)nrd;
                        process_input(c);
                    } else if (nrd == 0) {
                        if (!c->bye && c->nick[0]) broadcast(c, T_LEAVE, 0, c->nick, "отключился", NULL, 0);
                        c->bye = 1;
                        c->closing = 1;
                        c->outlen = 0;
                    } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                        c->closing = 1;
                        c->outlen = 0;
                    }
                }
                if (!c->closing && (evs[i].events & EPOLLOUT)) flush_out(c);
                if (c->closing && c->outlen == 0) {
                    printf("Клиент отключился\n");
                    fflush(stdout);
                    remove_client(c);
                    continue;
                }
                rearm(c);
            }
        }
    }
    while (clients) remove_client(clients);
    close(lfd);
    close(epfd);
    printf("Сервер завершен\n");
    return 0;
}
