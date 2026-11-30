#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <netinet/udp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#define DEFAULT_SERVER_PORT 39010
#define DEFAULT_CLIENT_BASE 39100
#define MAX_PAYLOAD 1200
#define CLOSE_MSG "CLOSE"

static volatile sig_atomic_t stop_flag = 0;
static uint16_t g_id = 1;

static void on_signal(int s) { (void)s; stop_flag = 1; }

static uint16_t csum(const void *buf, size_t len) {
    const uint16_t *p = (const uint16_t *)buf;
    uint32_t sum = 0;
    while (len > 1) {
        sum += *p++;
        len -= 2;
    }
    if (len) sum += *(const uint8_t *)p;
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return (uint16_t)(~sum);
}

static uint16_t udp_csum(uint32_t sip, uint32_t dip, const void *udp, size_t len) {
    uint8_t tmp[12 + 8 + MAX_PAYLOAD];
    size_t n = 12 + len;
    if (n > sizeof(tmp)) return 0;
    memcpy(tmp, &sip, 4);
    memcpy(tmp + 4, &dip, 4);
    tmp[8] = 0;
    tmp[9] = IPPROTO_UDP;
    tmp[10] = 0;
    tmp[11] = 0;
    memcpy(tmp + 12, udp, len);
    uint16_t c = csum(tmp, n);
    if (c == 0) c = 0xffff;
    return c;
}

static void send_raw(int fd, uint32_t sip, uint32_t dip, uint16_t sport, uint16_t dport, const char *payload, size_t plen) {
    if (plen > MAX_PAYLOAD) plen = MAX_PAYLOAD;
    uint8_t pkt[28 + MAX_PAYLOAD];
    size_t total = 28 + plen;
    memset(pkt, 0, total);
    struct iphdr *ip = (struct iphdr *)pkt;
    struct udphdr *u = (struct udphdr *)(pkt + 20);
    ip->ihl = 5;
    ip->version = 4;
    ip->tot_len = htons((uint16_t)total);
    ip->id = htons(g_id++);
    ip->ttl = 64;
    ip->protocol = IPPROTO_UDP;
    ip->saddr = sip;
    ip->daddr = dip;
    ip->check = 0;
    ip->check = csum(ip, 20);
    u->source = htons(sport);
    u->dest = htons(dport);
    u->len = htons((uint16_t)(8 + plen));
    memcpy(pkt + 28, payload, plen);
    u->check = udp_csum(sip, dip, u, 8 + plen);
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = dip;
    dst.sin_port = htons(dport);
    if (sendto(fd, pkt, total, 0, (struct sockaddr *)&dst, sizeof(dst)) == -1)
        perror("sendto");
}

static uint32_t local_ip_for(const char *server) {
    int tmp = socket(AF_INET, SOCK_DGRAM, 0);
    if (tmp == -1) return 0;
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(9);
    if (inet_pton(AF_INET, server, &dst.sin_addr) != 1) {
        close(tmp);
        return 0;
    }
    if (connect(tmp, (struct sockaddr *)&dst, sizeof(dst)) == -1) {
        close(tmp);
        return 0;
    }
    struct sockaddr_in local;
    socklen_t len = sizeof(local);
    uint32_t ip = 0;
    if (getsockname(tmp, (struct sockaddr *)&local, &len) == 0) ip = local.sin_addr.s_addr;
    close(tmp);
    return ip;
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 4) {
        fprintf(stderr, "Использование: %s <ip сервера> [порт сервера] [порт клиента]\n", argv[0]);
        return 1;
    }
    uint16_t srvport = DEFAULT_SERVER_PORT;
    if (argc >= 3) {
        char *end;
        long p = strtol(argv[2], &end, 10);
        if (*end || p < 1024 || p > 65535) {
            fprintf(stderr, "Некорректный порт сервера\n");
            return 1;
        }
        srvport = (uint16_t)p;
    }
    uint16_t cport = (uint16_t)(DEFAULT_CLIENT_BASE + (unsigned)(getpid() % 900));
    if (argc == 4) {
        char *end;
        long p = strtol(argv[3], &end, 10);
        if (*end || p < 1024 || p > 65535) {
            fprintf(stderr, "Некорректный порт клиента\n");
            return 1;
        }
        cport = (uint16_t)p;
    }
    if (cport == srvport) {
        fprintf(stderr, "Порты клиента и сервера не должны совпадать\n");
        return 1;
    }
    uint32_t srv_ip;
    if (inet_pton(AF_INET, argv[1], &srv_ip) != 1) {
        fprintf(stderr, "Некорректный IP-адрес\n");
        return 1;
    }
    uint32_t lip = local_ip_for(argv[1]);
    if (!lip) {
        fprintf(stderr, "Не удалось определить локальный IP-адрес\n");
        return 1;
    }
    int fd = socket(AF_INET, SOCK_RAW, IPPROTO_UDP);
    if (fd == -1) {
        perror("socket (нужны права root)");
        return 1;
    }
    int one = 1;
    if (setsockopt(fd, IPPROTO_IP, IP_HDRINCL, &one, sizeof(one)) == -1) {
        perror("setsockopt");
        close(fd);
        return 1;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    char lipstr[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &lip, lipstr, sizeof(lipstr));
    printf("Echo-клиент %s:%u -> сервер %s:%u. Для выхода введите /exit\n", lipstr, cport, argv[1], srvport);
    fflush(stdout);
    uint8_t buf[65536];
    char line[MAX_PAYLOAD];
    while (!stop_flag) {
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(fd, &rs);
        FD_SET(STDIN_FILENO, &rs);
        int maxfd = fd > STDIN_FILENO ? fd : STDIN_FILENO;
        int r = select(maxfd + 1, &rs, NULL, NULL, NULL);
        if (r == -1) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }
        if (FD_ISSET(fd, &rs)) {
            ssize_t n = recvfrom(fd, buf, sizeof(buf), 0, NULL, NULL);
            if (n < 0) {
                if (errno == EINTR || errno == EAGAIN) continue;
                perror("recvfrom");
                break;
            }
            if ((size_t)n < 28) continue;
            const struct iphdr *ip = (const struct iphdr *)buf;
            if (ip->version != 4 || ip->ihl < 5) continue;
            if (ntohs(ip->frag_off) & 0x1fff) continue;
            if (ip->saddr != srv_ip) continue;
            size_t off = (size_t)ip->ihl * 4;
            if ((size_t)n < off + sizeof(struct udphdr)) continue;
            const struct udphdr *u = (const struct udphdr *)(buf + off);
            if (ntohs(u->dest) != cport) continue;
            if (ntohs(u->source) != srvport) continue;
            const uint8_t *payload = buf + off + sizeof(struct udphdr);
            size_t plen = (size_t)n - off - sizeof(struct udphdr);
            uint16_t ulen = ntohs(u->len);
            if (ulen >= 8 && (size_t)ulen - 8 < plen) plen = (size_t)ulen - 8;
            if (plen > MAX_PAYLOAD) plen = MAX_PAYLOAD;
            char text[MAX_PAYLOAD + 1];
            memcpy(text, payload, plen);
            text[plen] = '\0';
            printf("сервер: %s\n", text);
            fflush(stdout);
        }
        if (FD_ISSET(STDIN_FILENO, &rs)) {
            if (!fgets(line, sizeof(line), stdin)) {
                stop_flag = 1;
            } else {
                line[strcspn(line, "\r\n")] = '\0';
                if (!strcmp(line, "/exit")) {
                    stop_flag = 1;
                } else if (line[0]) {
                    char pkt[MAX_PAYLOAD + 4];
                    int len = snprintf(pkt, sizeof(pkt), "MSG|%s", line);
                    send_raw(fd, lip, srv_ip, cport, srvport, pkt, (size_t)len);
                }
            }
        }
    }
    send_raw(fd, lip, srv_ip, cport, srvport, CLOSE_MSG, strlen(CLOSE_MSG));
    usleep(50000);
    close(fd);
    puts("Клиент завершен");
    return 0;
}
