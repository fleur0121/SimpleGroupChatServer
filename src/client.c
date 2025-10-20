#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <unistd.h>

#define BUF_SIZE 1024

struct message
{
    uint8_t type;
    uint32_t ip;
    uint16_t port;
    char message[BUF_SIZE - 7];
};

struct client_args
{
    int sfd;
    FILE *log_file;
};

int convert(uint8_t *buf, ssize_t buf_size, char *str, ssize_t str_size)
{
    if (buf == NULL || str == NULL || buf_size <= 0 ||
        str_size < (buf_size * 2 + 1))
    {
        return -1;
    }
    for (int i = 0; i < buf_size; i++)
    {
        sprintf(str + i * 2, "%02X", buf[i]);
    }
    str[buf_size * 2] = '\0';
    return 0;
}

void *receive_msg(void *arg)
{
    struct client_args *args = (struct client_args *)arg;
    uint8_t type;

    for (;;)
    {
        ssize_t n = 0;
        size_t total_read = 0;
        uint8_t *type_ptr = &type;
        while (total_read < 1)
        {
            n = read(args->sfd, type_ptr + total_read, 1 - total_read);
            if (n == 0)
            {
                return NULL;
            }
            else if (n == -1)
            {
                if (errno == EAGAIN || errno == EWOULDBLOCK)
                {
                    continue;
                }
                else
                {
                    perror("read() failed");
                    exit(EXIT_FAILURE);
                }
            }
            total_read += n;
        }
        if (type == 1)
        {
            break;
        }
        if (total_read > 0)
        {
            uint32_t ip;
            uint16_t port;
            read(args->sfd, &ip, 4);
            read(args->sfd, &port, 2);
            ip = ntohl(ip);
            port = ntohs(port);

            if (type == 1)
            {
                break;
            }

            char ip_txt[INET_ADDRSTRLEN];
            struct in_addr addr;
            addr.s_addr = htonl(ip);

            if (inet_ntop(AF_INET, &addr, ip_txt, sizeof(ip_txt)) == NULL)
            {
                perror("inet_ntop() failed");
                exit(EXIT_FAILURE);
            }

            char msg[BUF_SIZE];
            size_t msg_len = 0;
            while (msg_len < sizeof(msg) - 1)
            {
                ssize_t bytes_read = read(args->sfd, &msg[msg_len], 1);
                if (bytes_read == -1)
                {
                    if (errno == EAGAIN || errno == EWOULDBLOCK)
                    {
                        break;
                    }
                    else
                    {
                        perror("read() failed");
                        exit(EXIT_FAILURE);
                    }
                }
                if (bytes_read == 0)
                {
                    break;
                }
                if (msg[msg_len] == '\n')
                {
                    msg_len++;
                    break;
                }
                msg_len++;
            }
            fprintf(stdout, "%-15s%-10u%s", ip_txt, port, msg);
            fprintf(args->log_file, "%-15s%-10u%s", ip_txt, port, msg);
        }
    }
    return NULL;
}

void send_end_msg(int sfd)
{
    char buf[2];
    buf[0] = 1;
    buf[1] = '\n';
    if (write(sfd, buf, 2) == -1)
    {
        perror("write() failed");
        exit(EXIT_FAILURE);
    }
}

void send_msg(int sfd, char *msg, size_t msg_size)
{
    char buf[msg_size + 2];
    buf[0] = 0;
    memcpy(buf + 1, msg, msg_size);
    buf[msg_size + 1] = '\n';
    if (write(sfd, buf, msg_size + 2) == -1)
    {
        perror("write() failed");
        exit(EXIT_FAILURE);
    }
}

void send_random_msg(int sfd, int count)
{
    for (int i = 0; i < count; i++)
    {
        size_t buf_size = 64;
        uint8_t buf[buf_size];

        if (getentropy(buf, buf_size) != 0)
        {
            perror("getentropy() failed");
            exit(EXIT_FAILURE);
        }
        char str[buf_size * 2 + 1];

        if (convert(buf, buf_size, str, sizeof(str)) != 0)
        {
            perror("convert() failed");
            exit(EXIT_FAILURE);
        }
        send_msg(sfd, str, strlen(str));
    }
}

int main(int argc, char *argv[])
{
    char *ip = argv[1];
    int port = atoi(argv[2]);
    int num_msg = atoi(argv[3]);
    char *log_path = argv[4];

    if (port <= 0)
    {
        perror("Invalid arguments");
        exit(EXIT_FAILURE);
    }

    struct client_args args = {.sfd = -1, .log_file = NULL};

    args.log_file = fopen(log_path, "w");
    if (!args.log_file)
    {
        perror("fopen() failed");
        exit(EXIT_FAILURE);
    }

    args.sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (args.sfd == -1)
    {
        perror("socket() failed");
        fclose(args.log_file);
        exit(EXIT_FAILURE);
    }
    int flags = fcntl(args.sfd, F_GETFL, 0);
    fcntl(args.sfd, F_SETFL, flags & ~O_NONBLOCK);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) <= 0)
    {
        perror("inet_pton() failed");
        close(args.sfd);
        fclose(args.log_file);
        exit(EXIT_FAILURE);
    }

    if (connect(args.sfd, (struct sockaddr *)&addr, sizeof(addr)) != 0)
    {
        perror("connect() failed");
        close(args.sfd);
        fclose(args.log_file);
        exit(EXIT_FAILURE);
    }

    pthread_t tid;
    if (pthread_create(&tid, NULL, receive_msg, &args) != 0)
    {
        perror("pthread_create() failed");
        close(args.sfd);
        fclose(args.log_file);
        exit(EXIT_FAILURE);
    }

    send_random_msg(args.sfd, num_msg);
    send_end_msg(args.sfd);

    if (pthread_join(tid, NULL) != 0)
    {
        perror("pthread_join() failed");
        close(args.sfd);
        fclose(args.log_file);
        exit(EXIT_FAILURE);
    }
    fclose(args.log_file);
    close(args.sfd);
    return 0;
}
