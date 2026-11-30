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
#include <sys/socket.h>
#include <unistd.h>

#define DEFAULT_PORT 39010
#define MAX_PAYLOAD 1200
#define CLOSE_MSG "CLOSE"

typedef struct Peer {
    uint32_t ip;
    uint16_t port;
    unsigned count;
    struct Peer *next;
} Peer;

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

static Peer *get_peer(Peer **list, uint32_t ip, uint16_t port) {
    for (Peer *p = *list; p; p = p->next)
        if (p->ip == ip && p->port == port) return p;
    Peer *p = malloc(sizeof(Peer));
    if (!p) return NULL;
    p->ip = ip;
    p->port = port;
    p->count = 0;
    p->next = *list;
    *list = p;
    return p;
}

static void drop_peer(Peer **list, uint32_t ip, uint16_t port) {
    Peer **pp = list;
    while (*pp && !((*pp)->ip == ip && (*pp)->port == port)) pp = &(*pp)->next;
    if (*pp) {
        Peer *t = *pp;
        *pp = t->next;
        free(t);
    }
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
    printf("Echo-сервер (raw, UDP) на порту %d\n", port);
    fflush(stdout);
    Peer *peers = NULL;
    uint8_t buf[65536];
    while (!stop_flag) {
        ssize_t n = recvfrom(fd, buf, sizeof(buf), 0, NULL, NULL);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("recvfrom");
            break;
        }
        if ((size_t)n < 28) continue;
        const struct iphdr *ip = (const struct iphdr *)buf;
        if (ip->version != 4 || ip->ihl < 5) continue;
        if (ntohs(ip->frag_off) & 0x1fff) continue;
        size_t off = (size_t)ip->ihl * 4;
        if ((size_t)n < off + sizeof(struct udphdr)) continue;
        const struct udphdr *u = (const struct udphdr *)(buf + off);
        uint16_t dport = ntohs(u->dest);
        if (dport != (uint16_t)port) continue;
        uint16_t sport = ntohs(u->source);
        uint32_t sip = ip->saddr;
        const uint8_t *payload = buf + off + sizeof(struct udphdr);
        size_t plen = (size_t)n - off - sizeof(struct udphdr);
        uint16_t ulen = ntohs(u->len);
        if (ulen >= 8 && (size_t)ulen - 8 < plen) plen = (size_t)ulen - 8;
        if (plen > MAX_PAYLOAD) plen = MAX_PAYLOAD;
        char msg[MAX_PAYLOAD + 1];
        memcpy(msg, payload, plen);
        msg[plen] = '\0';
        char ipstr[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &sip, ipstr, sizeof(ipstr));
        if (!strcmp(msg, CLOSE_MSG)) {
            drop_peer(&peers, sip, sport);
            printf("Клиент %s:%u отключился, счетчик сброшен\n", ipstr, sport);
            fflush(stdout);
            send_raw(fd, ip->daddr, sip, (uint16_t)port, sport, "BYE", 3);
            continue;
        }
        const char *text = msg;
        if (!strncmp(msg, "MSG|", 4)) text = msg + 4;
        Peer *p = get_peer(&peers, sip, sport);
        if (!p) continue;
        p->count++;
        char reply[MAX_PAYLOAD + 16];
        int rl = snprintf(reply, sizeof(reply), "%s %u", text, p->count);
        printf("%s:%u -> %s\n", ipstr, sport, text);
        fflush(stdout);
        send_raw(fd, ip->daddr, sip, (uint16_t)port, sport, reply, (size_t)rl);
    }
    close(fd);
    while (peers) {
        Peer *t = peers;
        peers = peers->next;
        free(t);
    }
    puts("Сервер завершен");
    return 0;
}
