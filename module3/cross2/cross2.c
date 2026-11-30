#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_DRIVERS 64
#define TEXT_SIZE 160
#define CLI_MTYPE 1

enum { CMD_TASK = 1, CMD_STATUS = 2, CMD_EXIT = 3 };
enum { RESP_TEXT = 10 };

typedef struct {
    long mtype;
    int cmd;
    long value;
    pid_t pid;
    char text[TEXT_SIZE];
} Msg;

static int qid = -1;
static volatile sig_atomic_t stop_flag = 0;

static void on_signal(int s) { (void)s; stop_flag = 1; }

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static void reply(const char *text) {
    Msg m;
    memset(&m, 0, sizeof(m));
    m.mtype = CLI_MTYPE;
    m.cmd = RESP_TEXT;
    m.pid = getpid();
    snprintf(m.text, sizeof(m.text), "%s", text);
    msgsnd(qid, &m, sizeof(Msg) - sizeof(long), 0);
}

static void driver_loop(void) {
    int busy = 0;
    long long end_ms = 0;
    Msg m;
    size_t sz = sizeof(Msg) - sizeof(long);
    for (;;) {
        if (busy && now_ms() >= end_ms) {
            busy = 0;
            char buf[TEXT_SIZE];
            snprintf(buf, sizeof(buf), "Driver %d: задача завершена, статус Available", (int)getpid());
            reply(buf);
        }
        long timeout = 200;
        if (busy) {
            long long remain = end_ms - now_ms();
            if (remain < 0) remain = 0;
            if (remain < timeout) timeout = remain;
        }
        if (timeout > 0) poll(NULL, 0, (int)timeout);
        while (msgrcv(qid, &m, sz, getpid(), IPC_NOWAIT) != -1) {
            if (m.cmd == CMD_TASK) {
                if (busy) {
                    long long remain = end_ms - now_ms();
                    if (remain < 0) remain = 0;
                    long secs = (remain + 999) / 1000;
                    if (secs < 1) secs = 1;
                    char buf[TEXT_SIZE];
                    snprintf(buf, sizeof(buf), "Driver %d: Busy %ld", (int)getpid(), secs);
                    reply(buf);
                } else {
                    end_ms = now_ms() + m.value * 1000LL;
                    busy = 1;
                    char buf[TEXT_SIZE];
                    snprintf(buf, sizeof(buf), "Driver %d: задача принята (%ld с), статус Busy", (int)getpid(), m.value);
                    reply(buf);
                }
            } else if (m.cmd == CMD_STATUS) {
                if (busy) {
                    long long remain = end_ms - now_ms();
                    if (remain < 0) remain = 0;
                    long secs = (remain + 999) / 1000;
                    if (secs < 1) secs = 1;
                    char buf[TEXT_SIZE];
                    snprintf(buf, sizeof(buf), "Driver %d: Busy %ld", (int)getpid(), secs);
                    reply(buf);
                } else {
                    char buf[TEXT_SIZE];
                    snprintf(buf, sizeof(buf), "Driver %d: Available", (int)getpid());
                    reply(buf);
                }
            } else if (m.cmd == CMD_EXIT) {
                exit(0);
            }
        }
    }
}

typedef struct {
    pid_t pid;
    int busy;
} Driver;

static Driver drivers[MAX_DRIVERS];
static int ndrivers = 0;

static Driver *find_driver(pid_t pid) {
    for (int i = 0; i < ndrivers; i++)
        if (drivers[i].pid == pid) return &drivers[i];
    return NULL;
}

static int send_to_driver(pid_t pid, int cmd, long value) {
    Msg m;
    memset(&m, 0, sizeof(m));
    m.mtype = pid;
    m.cmd = cmd;
    m.value = value;
    return msgsnd(qid, &m, sizeof(Msg) - sizeof(long), IPC_NOWAIT);
}

static int alive(pid_t pid) {
    return kill(pid, 0) == 0 || errno != ESRCH;
}

static void prune_dead(void) {
    for (int i = ndrivers - 1; i >= 0; i--) {
        if (!alive(drivers[i].pid)) {
            printf("Driver %d завершился (процесс не найден)\n> ", (int)drivers[i].pid);
            fflush(stdout);
            for (int j = i; j < ndrivers - 1; j++) drivers[j] = drivers[j + 1];
            ndrivers--;
        }
    }
}

static void print_prompt(void) {
    printf("> ");
    fflush(stdout);
}

static void shutdown_all(void) {
    for (int i = 0; i < ndrivers; i++) send_to_driver(drivers[i].pid, CMD_EXIT, 0);
    long long deadline = now_ms() + 2000;
    for (int i = 0; i < ndrivers; i++) {
        while (waitpid(drivers[i].pid, NULL, WNOHANG) == 0) {
            if (now_ms() > deadline) {
                kill(drivers[i].pid, SIGKILL);
                waitpid(drivers[i].pid, NULL, 0);
                break;
            }
            poll(NULL, 0, 20);
        }
    }
    if (qid != -1) msgctl(qid, IPC_RMID, NULL);
}

static void cmd_create_driver(void) {
    if (ndrivers >= MAX_DRIVERS) {
        printf("Достигнут лимит драйверов (%d)\n", MAX_DRIVERS);
        return;
    }
    pid_t pid = fork();
    if (pid == -1) {
        perror("fork");
        return;
    }
    if (pid == 0) {
        driver_loop();
        exit(0);
    }
    drivers[ndrivers].pid = pid;
    drivers[ndrivers].busy = 0;
    ndrivers++;
    printf("Создан Driver %d (Available)\n", (int)pid);
}

static void cmd_send_task(char *pid_str, char *timer_str) {
    if (!pid_str || !timer_str) {
        printf("Использование: send_task <pid> <task_timer>\n");
        return;
    }
    char *end1, *end2;
    long pid = strtol(pid_str, &end1, 10);
    long timer = strtol(timer_str, &end2, 10);
    if (*end1 || pid <= 0) {
        printf("Некорректный pid\n");
        return;
    }
    if (*end2 || timer <= 0) {
        printf("Некорректный таймер\n");
        return;
    }
    Driver *d = find_driver((pid_t)pid);
    if (!d || !alive((pid_t)pid)) {
        printf("Driver %ld не найден\n", pid);
        return;
    }
    if (send_to_driver((pid_t)pid, CMD_TASK, timer) == -1) {
        perror("msgsnd");
        return;
    }
    d->busy = 1;
}

static void cmd_get_status(char *pid_str) {
    if (!pid_str) {
        printf("Использование: get_status <pid>\n");
        return;
    }
    char *end;
    long pid = strtol(pid_str, &end, 10);
    if (*end || pid <= 0) {
        printf("Некорректный pid\n");
        return;
    }
    if (!find_driver((pid_t)pid) || !alive((pid_t)pid)) {
        printf("Driver %ld не найден\n", pid);
        return;
    }
    if (send_to_driver((pid_t)pid, CMD_STATUS, 0) == -1) {
        perror("msgsnd");
        return;
    }
    size_t sz = sizeof(Msg) - sizeof(long);
    long long deadline = now_ms() + 1000;
    Msg m;
    for (;;) {
        if (msgrcv(qid, &m, sz, CLI_MTYPE, IPC_NOWAIT) != -1) {
            printf("%s\n", m.text);
            if (m.pid == (pid_t)pid) return;
        } else if (errno != ENOMSG) {
            perror("msgrcv");
            return;
        }
        if (now_ms() > deadline) {
            printf("Нет ответа от Driver %ld\n", pid);
            return;
        }
        poll(NULL, 0, 20);
    }
}

static void cmd_get_drivers(void) {
    if (ndrivers == 0) {
        printf("Нет запущенных драйверов\n");
        return;
    }
    for (int i = 0; i < ndrivers; i++) {
        const char *st = alive(drivers[i].pid) ? (drivers[i].busy ? "Busy" : "Available") : "(не отвечает)";
        printf("Driver %d: %s\n", (int)drivers[i].pid, st);
    }
}

static void drain_responses(void) {
    Msg m;
    size_t sz = sizeof(Msg) - sizeof(long);
    while (msgrcv(qid, &m, sz, CLI_MTYPE, IPC_NOWAIT) != -1) {
        printf("%s\n", m.text);
        Driver *d = find_driver(m.pid);
        if (d && strstr(m.text, "задача завершена")) d->busy = 0;
    }
}

int main(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    qid = msgget(IPC_PRIVATE, IPC_CREAT | 0666);
    if (qid == -1) {
        perror("msgget");
        return 1;
    }

    printf("Управление такси. Команды: create_driver, send_task <pid> <task_timer>, "
           "get_status <pid>, get_drivers, exit\n");
    print_prompt();

    char line[256];
    long long last_prune = 0;
    while (!stop_flag) {
        struct pollfd pfd = { .fd = STDIN_FILENO, .events = POLLIN, .revents = 0 };
        int r = poll(&pfd, 1, 300);
        if (r == -1 && errno != EINTR) {
            perror("poll");
            break;
        }
        drain_responses();
        if (now_ms() - last_prune > 500) {
            prune_dead();
            last_prune = now_ms();
        }
        if (r <= 0) continue;
        if (!fgets(line, sizeof(line), stdin)) break;
        line[strcspn(line, "\r\n")] = '\0';
        if (!line[0]) {
            print_prompt();
            continue;
        }
        char *save = NULL;
        char *cmd = strtok_r(line, " \t", &save);
        if (!strcmp(cmd, "create_driver")) {
            cmd_create_driver();
        } else if (!strcmp(cmd, "send_task")) {
            char *p = strtok_r(NULL, " \t", &save);
            char *t = strtok_r(NULL, " \t", &save);
            cmd_send_task(p, t);
        } else if (!strcmp(cmd, "get_status")) {
            char *p = strtok_r(NULL, " \t", &save);
            cmd_get_status(p);
        } else if (!strcmp(cmd, "get_drivers")) {
            cmd_get_drivers();
        } else if (!strcmp(cmd, "exit")) {
            break;
        } else {
            printf("Неизвестная команда: %s\n", cmd);
        }
        drain_responses();
        if (!stop_flag) print_prompt();
    }
    shutdown_all();
    return 0;
}
