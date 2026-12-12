#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <arpa/inet.h>

static void write_all(int fd, const char *data, int len)
{
    while (len > 0) {
        ssize_t written = write(fd, data, len);
        if (written <= 0) return;
        data += written;
        len  -= written;
    }
}

static void log_error(const char *text)
{
    write_all(STDERR_FILENO, text, strlen(text));
}

static int connect_to_server(const char *ip, int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);

    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1 ||
        connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void send_nick(int server, const char *nick)
{
    char message[128];
    int len = snprintf(message, sizeof message, "NICK %s\n", nick);
    write_all(server, message, len);
}

int main(int argc, char *argv[])
{
    if (argc < 3) {
        log_error("Usage: client <ip> <port> [nick]\n");
        return 1;
    }

    int server = connect_to_server(argv[1], atoi(argv[2]));
    if (server < 0) {
        log_error("Failed to connect to server\n");
        return 1;
    }

    if (argc > 3)
        send_nick(server, argv[3]);

    struct pollfd watch[2];
    watch[0].fd = STDIN_FILENO;  watch[0].events = POLLIN;  watch[0].revents = 0;
    watch[1].fd = server;        watch[1].events = POLLIN;  watch[1].revents = 0;

    char buffer[4096];
    while (poll(watch, 2, -1) >= 0) {
        int from, to;
        if (watch[1].revents) {
            from = server;
            to   = STDOUT_FILENO;
        } else {
            from = STDIN_FILENO;
            to   = server;
        }

        int n = read(from, buffer, sizeof buffer);
        if (n <= 0) break;

        write_all(to, buffer, n);
    }

    close(server);
    return 0;
}
