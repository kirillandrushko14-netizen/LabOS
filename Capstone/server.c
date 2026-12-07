// Быки и коровы (числа), TCP IPv4. Один процесс, epoll.
// Команды: NICK <имя> | LIST | CREATE <игра> <N> | JOIN <игра> | FIND | GUESS <число> | LEAVE | QUIT
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/epoll.h>
#include <netinet/in.h>

#define MAX_FDS     1024
#define MAX_GAMES   64
#define MAX_PLAYERS 8
#define LEN         4            // длина числа, цифры не повторяются

typedef struct Game Game;
typedef struct {
    int fd;                      // 0 = слот свободен
    char nick[32], buf[512];
    int len, tries;
    Game *game;
} Client;

struct Game {
    int used, started, max, count;
    char name[32], secret[LEN + 1];
    Client *players[MAX_PLAYERS];
};

static Client clients[MAX_FDS];
static Game games[MAX_GAMES];
static int epfd;
static volatile sig_atomic_t running = 1;

/* ---------- вывод ---------- */

// Сообщение в stderr напрямую через write()
static void elog(const char *fmt, ...)
{
    char msg[256];
    va_list ap; va_start(ap, fmt); int n = vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    write(STDERR_FILENO, msg, n);
}

static void send_line(Client *c, const char *msg)
{
    char line[1100];
    int n = snprintf(line, sizeof line, "%s\n", msg);
    send(c->fd, line, n, MSG_NOSIGNAL);   // сообщения короткие; обрыв обнаружится при read()
}

static void tell(Client *c, const char *fmt, ...)
{
    char msg[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    send_line(c, msg);
}

static void tell_all(Game *g, Client *except, const char *fmt, ...)
{
    char msg[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    for (int i = 0; i < g->count; i++)
        if (g->players[i] != except) send_line(g->players[i], msg);
}

/* ---------- игры ---------- */

static Game *find_game(const char *name)
{
    for (int i = 0; i < MAX_GAMES; i++)
        if (games[i].used && !strcmp(games[i].name, name)) return &games[i];
    return NULL;
}

static void join_game(Client *c, Game *g)
{
    g->players[g->count++] = c;
    c->game = g;
    c->tries = 0;
    tell(c, "OK Вы в игре '%s' (%d/%d)", g->name, g->count, g->max);
    tell_all(g, c, "INFO %s присоединился (%d/%d)", c->nick, g->count, g->max);
    if (g->count < g->max) return;

    g->started = 1;                          // все в сборе: загадываем число (тасуем цифры)
    char d[] = "0123456789";
    for (int i = 0; i < LEN; i++) {
        int j = i + rand() % (10 - i);
        char t = d[i]; d[i] = d[j]; d[j] = t;
        g->secret[i] = d[i];
    }
    tell_all(g, NULL, "START Игра началась! Угадайте число из %d разных цифр.", LEN);
}

static void leave_game(Client *c, const char *why)
{
    Game *g = c->game;
    if (!g) return;
    for (int i = 0; i < g->count; i++)
        if (g->players[i] == c) { g->players[i] = g->players[--g->count]; break; }
    c->game = NULL;
    if (g->count == 0) g->used = 0;          // пустая игра удаляется
    else tell_all(g, NULL, "INFO %s вышел (%s). Игра продолжается, игроков: %d", c->nick, why, g->count);
}

static void guess(Client *c, const char *s)
{
    Game *g = c->game;
    if (!g || !g->started) { tell(c, "ERR Вы не в начатой игре"); return; }

    int ok = strlen(s) == LEN;
    for (int i = 0; ok && i < LEN; i++)
        ok = isdigit((unsigned char)s[i]) && !memchr(s, s[i], i);
    if (!ok) { tell(c, "ERR Нужно число из %d разных цифр", LEN); return; }

    int bulls = 0, cows = 0;
    for (int i = 0; i < LEN; i++) {
        if (s[i] == g->secret[i]) bulls++;
        else if (strchr(g->secret, s[i])) cows++;
    }
    c->tries++;

    if (bulls == LEN) {
        tell_all(g, NULL, "WIN %s угадал %s за %d попыток. Игра окончена.", c->nick, g->secret, c->tries);
        for (int i = 0; i < g->count; i++) g->players[i]->game = NULL;
        g->used = 0;
        return;
    }
    tell(c, "RESULT %s: быки=%d коровы=%d", s, bulls, cows);
    tell_all(g, c, "INFO %s пробует %s: быки=%d коровы=%d", c->nick, s, bulls, cows);
}

/* ---------- команды ---------- */

static void handle(Client *c, char *line)
{
    char cmd[16] = "", a[64] = "", b[64] = "";
    sscanf(line, "%15s %63s %63s", cmd, a, b);
    for (char *p = cmd; *p; p++) *p = toupper((unsigned char)*p);

    int idle = !c->game;
    if (!*cmd) return;

    if (!strcmp(cmd, "NICK") && *a && strlen(a) < sizeof c->nick) {
        strcpy(c->nick, a);
        tell(c, "OK Ваш ник: %s", a);
    } else if (!strcmp(cmd, "LIST")) {
        for (int i = 0; i < MAX_GAMES; i++)
            if (games[i].used)
                tell(c, "GAME %s %d/%d %s", games[i].name, games[i].count, games[i].max,
                     games[i].started ? "идёт" : "ожидание");
        tell(c, "OK");
    } else if (!strcmp(cmd, "CREATE") || !strcmp(cmd, "JOIN") || !strcmp(cmd, "FIND")) {
        if (!idle) { tell(c, "ERR Сначала LEAVE"); return; }
        Game *g = NULL;
        if (!strcmp(cmd, "CREATE")) {
            int n = atoi(b);
            if (!*a || strlen(a) >= sizeof g->name || n < 1 || n > MAX_PLAYERS) {
                tell(c, "ERR CREATE <имя> <игроков 1..%d>", MAX_PLAYERS); return;
            }
            if (find_game(a)) { tell(c, "ERR Имя занято"); return; }
            for (int i = 0; i < MAX_GAMES && !g; i++) if (!games[i].used) g = &games[i];
            if (!g) { tell(c, "ERR Слишком много игр"); return; }
            memset(g, 0, sizeof *g);
            g->used = 1; g->max = n; strcpy(g->name, a);
        } else if (!strcmp(cmd, "JOIN")) {
            g = find_game(a);
        } else {                                       // FIND: первая ожидающая игра
            for (int i = 0; i < MAX_GAMES && !g; i++)
                if (games[i].used && !games[i].started) g = &games[i];
        }
        if (!g || g->started) { tell(c, "ERR Подходящей игры нет"); return; }
        join_game(c, g);
    } else if (!strcmp(cmd, "GUESS")) {
        guess(c, a);
    } else if (isdigit((unsigned char)cmd[0])) {       // просто число = попытка
        guess(c, cmd);
    } else if (!strcmp(cmd, "LEAVE")) {
        if (idle) { tell(c, "ERR Вы не в игре"); return; }
        leave_game(c, "ушёл");
        tell(c, "OK");
    } else if (!strcmp(cmd, "QUIT")) {
        shutdown(c->fd, SHUT_RDWR);                    // дальше read() вернёт 0 и клиент будет удалён
    } else {
        tell(c, "INFO Команды: NICK, LIST, CREATE <игра> <N>, JOIN <игра>, FIND, GUESS <число>, LEAVE, QUIT");
    }
}

/* ---------- сеть ---------- */

static void drop(Client *c)
{
    leave_game(c, "отключился");
    epoll_ctl(epfd, EPOLL_CTL_DEL, c->fd, NULL);
    close(c->fd);
    memset(c, 0, sizeof *c);
}

static void on_read(Client *c)
{
    int n = read(c->fd, c->buf + c->len, sizeof c->buf - c->len);
    if (n <= 0) { drop(c); return; }
    c->len += n;

    // TCP — поток байт: разбираем все целые строки, неполный хвост оставляем в буфере
    char *start = c->buf, *end = c->buf + c->len, *nl;
    while ((nl = memchr(start, '\n', end - start))) {
        *nl = '\0';
        handle(c, start);
        start = nl + 1;
    }
    c->len = end - start;
    memmove(c->buf, start, c->len);
    if (c->len == sizeof c->buf) drop(c);              // строка слишком длинная
}

static void stop(int sig) { (void)sig; running = 0; }

int main(int argc, char *argv[])
{
    if (argc < 2) { elog("Usage: %s <port>\n", argv[0]); return 1; }

    struct sigaction sa = { .sa_handler = stop };
    sigaction(SIGINT, &sa, NULL);
    srand(time(NULL) ^ getpid());

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(atoi(argv[1])) };
    if (bind(server_fd, (struct sockaddr *)&addr, sizeof addr) == -1 || listen(server_fd, 16) == -1) {
        elog("Failed to bind/listen: %s\n", strerror(errno));
        return 1;
    }
    elog("Server is accepting connections on port %s\n", argv[1]);

    epfd = epoll_create1(0);
    struct epoll_event ev = { .events = EPOLLIN, .data.fd = server_fd };
    epoll_ctl(epfd, EPOLL_CTL_ADD, server_fd, &ev);

    while (running) {
        if (epoll_wait(epfd, &ev, 1, -1) < 1) continue;   // EINTR при Ctrl+C
        if (ev.data.fd != server_fd) { on_read(&clients[ev.data.fd]); continue; }

        int fd = accept(server_fd, NULL, NULL);
        if (fd < 0) continue;
        if (fd >= MAX_FDS) { close(fd); continue; }
        clients[fd].fd = fd;
        snprintf(clients[fd].nick, sizeof clients[fd].nick, "player%d", fd);
        struct epoll_event cev = { .events = EPOLLIN, .data.fd = fd };
        epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &cev);
        tell(&clients[fd], "INFO Привет, %s! Введите любую команду для справки.", clients[fd].nick);
    }

    close(server_fd);
    close(epfd);
    return 0;
}
