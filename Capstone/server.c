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
#include <poll.h>
#include <netinet/in.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define MAX_FDS       1024
#define MAX_GAMES     64
#define MAX_PLAYERS   8
#define DIGITS        4
#define NICK_SIZE     32
#define NAME_SIZE     32
#define INPUT_SIZE    512
#define MESSAGE_SIZE  1024

typedef struct Game Game;

typedef struct {
    int  active;
    int  fd;
    char nick[NICK_SIZE];
    char input[INPUT_SIZE];
    int  input_len;
    int  tries;
    Game *game;
} Client;

struct Game {
    int  used;
    int  started;
    int  players_needed;
    int  players_count;
    char name[NAME_SIZE];
    char secret[DIGITS + 1];
    Client *players[MAX_PLAYERS];
};

static Client clients[MAX_FDS];
static Game   games[MAX_GAMES];
static volatile sig_atomic_t running = 1;

static int streq(const char *a, const char *b)
{
    return strcmp(a, b) == 0;
}

static int in_game(const Client *c)
{
    return c->game != NULL;
}

static void to_upper(char *text)
{
    for (; *text; text++)
        *text = toupper((unsigned char)*text);
}

static void write_all(int fd, const char *data, int len)
{
    while (len > 0) {
        ssize_t written = write(fd, data, len);
        if (written <= 0) return;
        data += written;
        len  -= written;
    }
}

static void log_error(const char *fmt, ...)
{
    char text[256];
    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(text, sizeof text, fmt, args);
    va_end(args);

    if (len < 0) return;
    if (len >= (int)sizeof text) len = sizeof text - 1;
    write_all(STDERR_FILENO, text, len);
}

static void send_line(Client *c, const char *text)
{
    char line[MESSAGE_SIZE + 2];
    int len = snprintf(line, sizeof line, "%s\n", text);
    send(c->fd, line, len, MSG_NOSIGNAL);
}

static void tell(Client *c, const char *fmt, ...)
{
    char text[MESSAGE_SIZE];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof text, fmt, args);
    va_end(args);

    send_line(c, text);
}

static void tell_all(Game *g, Client *except, const char *fmt, ...)
{
    char text[MESSAGE_SIZE];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof text, fmt, args);
    va_end(args);

    for (int i = 0; i < g->players_count; i++) {
        if (g->players[i] != except)
            send_line(g->players[i], text);
    }
}

static Game *find_game(const char *name)
{
    for (int i = 0; i < MAX_GAMES; i++) {
        if (games[i].used && streq(games[i].name, name))
            return &games[i];
    }
    return NULL;
}

static Game *find_waiting_game(void)
{
    for (int i = 0; i < MAX_GAMES; i++) {
        if (games[i].used && !games[i].started)
            return &games[i];
    }
    return NULL;
}

static Game *find_free_slot(void)
{
    for (int i = 0; i < MAX_GAMES; i++) {
        if (!games[i].used)
            return &games[i];
    }
    return NULL;
}

static void make_secret(char *secret)
{
    int used[10] = {0};

    for (int i = 0; i < DIGITS; i++) {
        int digit;
        do {
            digit = rand() % 10;
        } while (used[digit]);

        used[digit] = 1;
        secret[i] = '0' + digit;
    }
    secret[DIGITS] = '\0';
}

static void start_game(Game *g)
{
    g->started = 1;
    make_secret(g->secret);
    tell_all(g, NULL, "START Игра началась! Угадайте число из %d разных цифр.", DIGITS);
}

static void join_game(Client *c, Game *g)
{
    g->players[g->players_count] = c;
    g->players_count++;
    c->game  = g;
    c->tries = 0;

    tell(c, "OK Вы в игре '%s' (%d/%d)", g->name, g->players_count, g->players_needed);
    tell_all(g, c, "INFO %s присоединился (%d/%d)", c->nick, g->players_count, g->players_needed);

    if (g->players_count == g->players_needed)
        start_game(g);
}

static void remove_player(Game *g, Client *c)
{
    for (int i = 0; i < g->players_count; i++) {
        if (g->players[i] == c) {
            int last = g->players_count - 1;
            g->players[i] = g->players[last];
            g->players_count--;
            return;
        }
    }
}

static void leave_game(Client *c, const char *reason)
{
    Game *g = c->game;
    if (!g) return;

    remove_player(g, c);
    c->game = NULL;

    if (g->players_count == 0)
        g->used = 0;
    else
        tell_all(g, NULL, "INFO %s вышел (%s). Игра продолжается, игроков: %d",
                 c->nick, reason, g->players_count);
}

static void end_game(Game *g)
{
    for (int i = 0; i < g->players_count; i++)
        g->players[i]->game = NULL;
    g->used = 0;
}

static int is_valid_guess(const char *attempt)
{
    if (strlen(attempt) != DIGITS) return 0;

    for (int i = 0; i < DIGITS; i++) {
        if (!isdigit((unsigned char)attempt[i])) return 0;

        for (int j = 0; j < i; j++) {
            if (attempt[j] == attempt[i]) return 0;
        }
    }
    return 1;
}

static void count_bulls_and_cows(const char *secret, const char *attempt, int *bulls, int *cows)
{
    *bulls = 0;
    *cows  = 0;

    for (int i = 0; i < DIGITS; i++) {
        if (attempt[i] == secret[i])
            (*bulls)++;
        else if (strchr(secret, attempt[i]))
            (*cows)++;
    }
}

static void guess(Client *c, const char *attempt)
{
    Game *g = c->game;
    if (!g || !g->started) { tell(c, "ERR Вы не в начатой игре"); return; }
    if (!is_valid_guess(attempt)) { tell(c, "ERR Нужно число из %d разных цифр", DIGITS); return; }

    int bulls, cows;
    count_bulls_and_cows(g->secret, attempt, &bulls, &cows);
    c->tries++;

    if (bulls == DIGITS) {
        tell_all(g, NULL, "WIN %s угадал %s за %d попыток. Игра окончена.",
                 c->nick, g->secret, c->tries);
        end_game(g);
        return;
    }

    tell(c, "RESULT %s: быки=%d коровы=%d", attempt, bulls, cows);
    tell_all(g, c, "INFO %s пробует %s: быки=%d коровы=%d", c->nick, attempt, bulls, cows);
}

static void cmd_nick(Client *c, const char *nick)
{
    if (*nick == '\0' || strlen(nick) >= NICK_SIZE) {
        tell(c, "ERR NICK <имя, до %d символов>", NICK_SIZE - 1);
        return;
    }
    snprintf(c->nick, sizeof c->nick, "%s", nick);
    tell(c, "OK Ваш ник: %s", c->nick);
}

static void cmd_list(Client *c)
{
    for (int i = 0; i < MAX_GAMES; i++) {
        Game *g = &games[i];
        if (!g->used) continue;

        tell(c, "GAME %s %d/%d %s", g->name, g->players_count, g->players_needed,
             g->started ? "идёт" : "ожидание");
    }
    tell(c, "OK");
}

static void cmd_create(Client *c, const char *name, int players_needed)
{
    if (in_game(c)) { tell(c, "ERR Сначала LEAVE"); return; }

    if (*name == '\0' || strlen(name) >= NAME_SIZE ||
        players_needed < 1 || players_needed > MAX_PLAYERS) {
        tell(c, "ERR CREATE <имя> <игроков 1..%d>", MAX_PLAYERS);
        return;
    }
    if (find_game(name)) { tell(c, "ERR Имя занято"); return; }

    Game *g = find_free_slot();
    if (!g) { tell(c, "ERR Слишком много игр"); return; }

    memset(g, 0, sizeof *g);
    g->used = 1;
    g->players_needed = players_needed;
    snprintf(g->name, sizeof g->name, "%s", name);

    join_game(c, g);
}

static void cmd_join(Client *c, const char *name)
{
    if (in_game(c)) { tell(c, "ERR Сначала LEAVE"); return; }

    Game *g = find_game(name);
    if (!g || g->started) { tell(c, "ERR Подходящей игры нет"); return; }

    join_game(c, g);
}

static void cmd_find(Client *c)
{
    if (in_game(c)) { tell(c, "ERR Сначала LEAVE"); return; }

    Game *g = find_waiting_game();
    if (!g) { tell(c, "ERR Подходящей игры нет"); return; }

    join_game(c, g);
}

static void cmd_leave(Client *c)
{
    if (!in_game(c)) { tell(c, "ERR Вы не в игре"); return; }

    leave_game(c, "ушёл");
    tell(c, "OK");
}

static void cmd_help(Client *c)
{
    tell(c, "INFO Команды: NICK, LIST, CREATE <игра> <N>, JOIN <игра>, FIND, GUESS <число>, LEAVE, QUIT");
}

static void handle_command(Client *c, char *line)
{
    char command[16] = "", arg1[64] = "", arg2[64] = "";
    sscanf(line, "%15s %63s %63s", command, arg1, arg2);
    to_upper(command);

    if (*command == '\0')                           return;
    else if (streq(command, "NICK"))                cmd_nick(c, arg1);
    else if (streq(command, "LIST"))                cmd_list(c);
    else if (streq(command, "CREATE"))              cmd_create(c, arg1, atoi(arg2));
    else if (streq(command, "JOIN"))                cmd_join(c, arg1);
    else if (streq(command, "FIND"))                cmd_find(c);
    else if (streq(command, "GUESS"))               guess(c, arg1);
    else if (isdigit((unsigned char)command[0]))    guess(c, command);
    else if (streq(command, "LEAVE"))               cmd_leave(c);
    else if (streq(command, "QUIT"))                shutdown(c->fd, SHUT_RDWR);
    else                                            cmd_help(c);
}

static void remove_client(Client *c)
{
    leave_game(c, "отключился");
    close(c->fd);
    memset(c, 0, sizeof *c);
}

static void process_input(Client *c)
{
    char *line = c->input;
    char *end  = c->input + c->input_len;
    char *newline;

    while ((newline = memchr(line, '\n', end - line)) != NULL) {
        *newline = '\0';
        handle_command(c, line);
        line = newline + 1;
    }

    c->input_len = end - line;
    memmove(c->input, line, c->input_len);
    if (c->input_len == INPUT_SIZE)
        remove_client(c);
}

static void on_readable(Client *c)
{
    int n = read(c->fd, c->input + c->input_len, INPUT_SIZE - c->input_len);

    if (n < 0 && errno == EINTR) return;
    if (n <= 0) { remove_client(c); return; }

    c->input_len += n;
    process_input(c);
}

static void accept_client(int server_fd)
{
    int fd = accept(server_fd, NULL, NULL);
    if (fd < 0) return;
    if (fd >= MAX_FDS) { close(fd); return; }

    Client *c = &clients[fd];
    memset(c, 0, sizeof *c);
    c->active = 1;
    c->fd = fd;
    snprintf(c->nick, sizeof c->nick, "player%d", fd);

    tell(c, "INFO Привет, %s! Введите любую команду для справки.", c->nick);
}

static void on_sigint(int sig)
{
    (void)sig;
    running = 0;
}

static void setup_signals(void)
{
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = on_sigint;
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    signal(SIGPIPE, SIG_IGN);
}

static int start_listening(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0 || listen(fd, 16) < 0) {
        log_error("Failed to bind/listen: %s\n", strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

static int build_poll_list(struct pollfd *list, int server_fd)
{
    int n = 0;

    list[n].fd = server_fd;
    list[n].events = POLLIN;
    list[n].revents = 0;
    n++;

    for (int fd = 0; fd < MAX_FDS; fd++) {
        if (!clients[fd].active) continue;

        list[n].fd = fd;
        list[n].events = POLLIN;
        list[n].revents = 0;
        n++;
    }
    return n;
}

int main(int argc, char *argv[])
{
    if (argc < 2) {
        log_error("Usage: %s <port>\n", argv[0]);
        return 1;
    }

    setup_signals();
    srand(time(NULL) ^ getpid());

    int server_fd = start_listening(atoi(argv[1]));
    if (server_fd < 0) return 1;
    log_error("Server is accepting connections on port %s\n", argv[1]);

    struct pollfd list[MAX_FDS + 1];
    while (running) {
        int n = build_poll_list(list, server_fd);

        if (poll(list, n, -1) < 1) continue;

        for (int i = 1; i < n; i++) {
            if (list[i].revents)
                on_readable(&clients[list[i].fd]);
        }

        if (list[0].revents & POLLIN)
            accept_client(server_fd);
    }

    close(server_fd);
    return 0;
}
