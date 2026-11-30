#include <arpa/inet.h>
#include <errno.h>
#include <net/ethernet.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <netinet/udp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define CHAT_PORT 39006
#define DNS_PORT 53

typedef struct {
    double t;
    uint8_t smac[6];
    uint8_t dmac[6];
    char sip[INET_ADDRSTRLEN];
    char dip[INET_ADDRSTRLEN];
    uint16_t sport;
    uint16_t dport;
    uint16_t plen;
    char info[160];
} Record;

static volatile sig_atomic_t stop_flag = 0;

static void on_signal(int s) { (void)s; stop_flag = 1; }

static int task6_match(const uint8_t *p, size_t n) {
    if (n < 44) return 0;
    return !memcmp(p, "JOIN", 4) || !memcmp(p, "CHAT", 4) || !memcmp(p, "LEAVE", 5);
}

static void dns_name(const uint8_t *p, size_t n, char *out, size_t outsz) {
    size_t pos = 12;
    size_t oi = 0;
    int labels = 0;
    if (outsz) out[0] = '\0';
    while (pos < n && labels < 10) {
        uint8_t l = p[pos];
        if (l == 0) break;
        labels++;
        pos++;
        if (pos + l > n) break;
        for (uint8_t i = 0; i < l; i++)
            if (oi + 1 < outsz) out[oi++] = (char)p[pos + i];
        if (oi + 1 < outsz) out[oi++] = '.';
        pos += l;
    }
    if (oi > 0 && out[oi - 1] == '.') oi--;
    out[oi] = '\0';
}

static void fmt_mac(const uint8_t *m, char *out) {
    snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
}

int main(int argc, char **argv) {
    int mode = 0;
    if (argc < 2 || argc > 3) {
        fprintf(stderr, "Использование: %s <chat|dns|all> [файл_отчета]\n", argv[0]);
        fprintf(stderr, "  chat - сегменты чата из задания 6 (порт %d)\n", CHAT_PORT);
        fprintf(stderr, "  dns  - DNS-запросы и ответы (порт %d)\n", DNS_PORT);
        fprintf(stderr, "  all  - все UDP-сегменты\n");
        return 1;
    }
    if (!strcmp(argv[1], "chat")) mode = 0;
    else if (!strcmp(argv[1], "dns")) mode = 1;
    else if (!strcmp(argv[1], "all")) mode = 2;
    else {
        fprintf(stderr, "Неизвестный фильтр: %s\n", argv[1]);
        return 1;
    }
    int fd = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL));
    if (fd == -1) {
        perror("socket (нужны права root)");
        return 1;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    printf("Захват начат (фильтр: %s). Для остановки нажмите Ctrl+C\n", argv[1]);
    fflush(stdout);
    struct timespec ts0;
    clock_gettime(CLOCK_MONOTONIC, &ts0);
    Record *recs = NULL;
    size_t count = 0, cap = 0;
    uint8_t buf[65536];
    while (!stop_flag) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) break;
            if (errno == EAGAIN) continue;
            perror("recv");
            break;
        }
        if ((size_t)n < sizeof(struct ethhdr) + sizeof(struct iphdr)) continue;
        const struct ethhdr *eth = (const struct ethhdr *)buf;
        if (ntohs(eth->h_proto) != ETH_P_IP) continue;
        const struct iphdr *ip = (const struct iphdr *)(buf + sizeof(struct ethhdr));
        if (ip->version != 4 || ip->ihl < 5) continue;
        size_t off = sizeof(struct ethhdr) + (size_t)ip->ihl * 4;
        if ((size_t)n < off + sizeof(struct udphdr)) continue;
        const struct udphdr *u = (const struct udphdr *)(buf + off);
        uint16_t sport = ntohs(u->source);
        uint16_t dport = ntohs(u->dest);
        const uint8_t *payload = buf + off + sizeof(struct udphdr);
        size_t plen = (size_t)n - off - sizeof(struct udphdr);
        uint16_t udplen = ntohs(u->len);
        if (udplen >= sizeof(struct udphdr) && (size_t)udplen - sizeof(struct udphdr) < plen)
            plen = (size_t)udplen - sizeof(struct udphdr);
        int ok = 0;
        if (mode == 0) ok = (sport == CHAT_PORT || dport == CHAT_PORT) && task6_match(payload, plen);
        else if (mode == 1) ok = (sport == DNS_PORT || dport == DNS_PORT);
        else ok = 1;
        if (!ok) continue;
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        double t = (double)(ts.tv_sec - ts0.tv_sec) + (double)(ts.tv_nsec - ts0.tv_nsec) / 1e9;
        if (count == cap) {
            cap = cap ? cap * 2 : 64;
            Record *r = realloc(recs, cap * sizeof(Record));
            if (!r) {
                fprintf(stderr, "Нет памяти\n");
                break;
            }
            recs = r;
        }
        Record *rec = &recs[count++];
        memset(rec, 0, sizeof(*rec));
        rec->t = t;
        memcpy(rec->smac, eth->h_source, 6);
        memcpy(rec->dmac, eth->h_dest, 6);
        struct in_addr s, d;
        s.s_addr = ip->saddr;
        d.s_addr = ip->daddr;
        inet_ntop(AF_INET, &s, rec->sip, sizeof(rec->sip));
        inet_ntop(AF_INET, &d, rec->dip, sizeof(rec->dip));
        rec->sport = sport;
        rec->dport = dport;
        rec->plen = (uint16_t)(plen > 65535 ? 65535 : plen);
        if (mode == 0) {
            char type[13] = "";
            char nick[33] = "";
            size_t i = 0;
            while (i < 12 && i < plen && payload[i]) {
                type[i] = (char)payload[i];
                i++;
            }
            type[i] = '\0';
            i = 0;
            while (i < 32 && 12 + i < plen && payload[12 + i]) {
                nick[i] = (char)payload[12 + i];
                i++;
            }
            nick[i] = '\0';
            snprintf(rec->info, sizeof(rec->info), "чат: %s от %s", type, nick);
        } else if (mode == 1) {
            char qname[128];
            dns_name(payload, plen, qname, sizeof(qname));
            snprintf(rec->info, sizeof(rec->info), "DNS %s: %s", dport == DNS_PORT ? "запрос" : "ответ", qname);
        } else {
            snprintf(rec->info, sizeof(rec->info), "UDP");
        }
    }
    close(fd);
    printf("\nЗахват завершен. Собрано сегментов: %zu\n\n", count);
    for (size_t i = 0; i < count; i++) {
        char sm[18], dm[18];
        fmt_mac(recs[i].smac, sm);
        fmt_mac(recs[i].dmac, dm);
        printf("+%09.6f с | MAC: %s -> %s | IP: %s -> %s | UDP: %u -> %u | данные: %u байт | %s\n",
               recs[i].t, dm, sm, recs[i].sip, recs[i].dip, recs[i].sport, recs[i].dport, recs[i].plen, recs[i].info);
    }
    if (argc == 3) {
        FILE *f = fopen(argv[2], "w");
        if (f) {
            fprintf(f, "Захват UDP-сегментов, фильтр: %s, всего: %zu\n", argv[1], count);
            for (size_t i = 0; i < count; i++) {
                char sm[18], dm[18];
                fmt_mac(recs[i].smac, sm);
                fmt_mac(recs[i].dmac, dm);
                fprintf(f, "+%09.6f с | MAC: %s -> %s | IP: %s -> %s | UDP: %u -> %u | данные: %u байт | %s\n",
                        recs[i].t, dm, sm, recs[i].sip, recs[i].dip, recs[i].sport, recs[i].dport, recs[i].plen, recs[i].info);
            }
            fclose(f);
            printf("Отчет сохранен в %s\n", argv[2]);
        } else {
            perror("fopen");
        }
    }
    free(recs);
    return 0;
}
