// Клиент: ждёт одновременно ввод с клавиатуры и сообщения сервера.  Запуск: client <ip> <port> [ник]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <arpa/inet.h>

static void elog(const char *msg)
{
    write(STDERR_FILENO, msg, strlen(msg));
}

int main(int argc, char *argv[])
{
    if (argc < 3) { elog("Usage: client <ip> <port> [nick]\n"); return 1; }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(atoi(argv[2])) };
    if (inet_pton(AF_INET, argv[1], &addr.sin_addr) <= 0 ||
        connect(fd, (struct sockaddr *)&addr, sizeof addr) == -1) {
        elog("Failed to connect to server\n");
        return 1;
    }

    char buf[4096];
    if (argc > 3) {
        int n = snprintf(buf, sizeof buf, "NICK %s\n", argv[3]);
        write(fd, buf, n);
    }

    struct pollfd fds[2] = { { STDIN_FILENO, POLLIN, 0 }, { fd, POLLIN, 0 } };
    while (poll(fds, 2, -1) >= 0) {
        int from = fds[1].revents ? fd : STDIN_FILENO;     // сервер приоритетнее
        int to   = from == fd ? STDOUT_FILENO : fd;
        int n = read(from, buf, sizeof buf);
        if (n <= 0) break;                                 // сервер закрыл соединение или Ctrl+D
        write(to, buf, n);
    }
    close(fd);
    return 0;
}
