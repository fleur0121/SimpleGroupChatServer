#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define BUF_SIZE 1024
#define CLIENT_SIZE 128

struct client_args
{
    atomic_bool running;

    int cfd;
    struct sockaddr_in sockaddr;

    struct server_args *server;

    pthread_t thread;
};

struct server_args
{
    atomic_bool running;

    int sfd;
    int port;
    atomic_int expected_clients;
    atomic_int ended_clients;
    pthread_mutex_t ended_client_mutex;

    struct client_args clients[CLIENT_SIZE];
    pthread_mutex_t clients_mutex;
    atomic_int num_clients;
};

struct message
{
    uint8_t type;
    uint32_t ip;
    uint16_t port;
    char message[BUF_SIZE - 7]; // 1024 - 1(type) - 4(ip) - 2(port)
};

void print_err(char *msg)
{
    perror(msg);
    exit(EXIT_FAILURE);
}

void set_non_blocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1)
    {
        print_err("fcntl F_GETFL failed");
    }
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1)
    {
        print_err("fcntl F_SETFL failed");
    }
}

void send_end_msg_all(struct server_args *server)
{
    char buf[BUF_SIZE];
    buf[0] = 1;
    buf[1] = '\n';
    pthread_mutex_lock(&server->clients_mutex);
    for (int i = 0; i < server->num_clients; i++)
    {
        if (server->clients[i].running)
        {
            if (write(server->clients[i].cfd, buf, 2) == -1)
            {
                print_err("write() failed");
            }
        }
    }
    pthread_mutex_unlock(&server->clients_mutex);
}

void send_msg_all(struct server_args *server, struct message *msg,
                  size_t msg_len)
{
    pthread_mutex_lock(&server->clients_mutex);
    int num_clients = server->num_clients;

    char buf[BUF_SIZE];
    buf[0] = msg->type;
    memcpy(buf + 1, &msg->ip, 4);
    memcpy(buf + 5, &msg->port, 2);
    memcpy(buf + 7, msg->message, msg_len);

    for (int i = 0; i < num_clients; i++)
    {
        if (server->clients[i].running)
        {
            if (write(server->clients[i].cfd, buf, msg_len + 7) < 0)
            {
                if (!(errno == EAGAIN || errno == EWOULDBLOCK))
                {
                    print_err("write() failed");
                }
            }
        }
    }
    pthread_mutex_unlock(&server->clients_mutex);
}

static void *handle_client(void *arg)
{
    struct client_args *client = (struct client_args *)arg;
    set_non_blocking(client->cfd);

    uint8_t type;

    while (client->running)
    {
        size_t total_read = 0;
        uint8_t *type_ptr = &type;
        ssize_t n = 0;
        while (total_read < 1)
        {
            n = read(client->cfd, type_ptr + total_read, 1 - total_read);
            if (n == -1)
            {
                if (!(errno == EAGAIN || errno == EWOULDBLOCK))
                {
                    print_err("read() failed");
                    break;
                }
                else
                {
                    continue;
                }
            }
            else if (n == 0)
            {
                return NULL;
            }
            total_read += n;
        }

        if (n > 0)
        {
            if (type == 1)
            {
                break;
            }
            else if (type == 0)
            {
                struct message msg;
                msg.type = 0;
                msg.ip = client->sockaddr.sin_addr.s_addr;
                msg.port = client->sockaddr.sin_port;

                size_t msg_len = 0;

                while (msg_len < sizeof(msg.message) - 1)
                {
                    ssize_t bytes_read = read(client->cfd, &msg.message[msg_len], 1);
                    if (bytes_read == -1)
                    {
                        if (errno == EAGAIN || errno == EWOULDBLOCK)
                        {
                            break;
                        }
                        else
                        {
                            print_err("read() failed");
                            break;
                        }
                    }
                    if (bytes_read == 0)
                    {
                        break;
                    }
                    msg_len++;
                    if (msg.message[msg_len - 1] == '\n')
                    {
                        break;
                    }
                }
                send_msg_all(client->server, &msg, msg_len);
            }
        }
    }
    pthread_mutex_lock(&client->server->ended_client_mutex);
    client->server->ended_clients++;
    pthread_mutex_unlock(&client->server->ended_client_mutex);
    return NULL;
}

int create_socket(int port)
{
    struct sockaddr_in addr;

    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sfd == -1)
    {
        print_err("socket() failed");
    }

    int opt = 1;
    if (setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) == -1)
    {
        close(sfd);
        print_err("setsockopt() failed");
    }

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) == -1)
    {
        close(sfd);
        print_err("bind() failed");
    }
    if (listen(sfd, CLIENT_SIZE) == -1)
    {
        close(sfd);
        print_err("listen() failed");
    }
    return sfd;
}

static void *client_acceptor(void *arg)
{
    struct server_args *args = (struct server_args *)arg;

    int sfd = create_socket(args->port);
    set_non_blocking(sfd);
    args->sfd = sfd;
    int num_clients = 0;

    while (args->running)
    {
        if (num_clients < args->expected_clients)
        {
            struct sockaddr_in addr;
            socklen_t len = sizeof(addr);
            int cfd = accept(sfd, (struct sockaddr *)&addr, &len);
            if (cfd == -1)
            {
                if (!(errno == EAGAIN || errno == EWOULDBLOCK))
                {
                    perror("accept() failed");
                }
                continue;
            }
            args->clients[num_clients].cfd = cfd;
            args->clients[num_clients].running = true;
            args->clients[num_clients].sockaddr = addr;
            args->clients[num_clients].server = args;
            args->clients[num_clients].thread = 0;
            if (pthread_create(&args->clients[num_clients].thread, NULL,
                               handle_client, &args->clients[num_clients]) != 0)
            {
                perror("pthread_create() failed");
                close(cfd);
                continue;
            }
            pthread_mutex_lock(&args->clients_mutex);
            num_clients++;
            args->num_clients = num_clients;
            pthread_mutex_unlock(&args->clients_mutex);
        }
    }
    return NULL;
}

int main(int argc, char *argv[])
{
    if (argc != 3)
    {
        print_err("wrong number of arguments");
    }
    int port = atoi(argv[1]);
    int expected_clients = atoi(argv[2]);

    if (port <= 0)
    {
        print_err("invalid arguments");
    }
    struct client_args clients[expected_clients];
    pthread_mutex_t clients_mutex = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_t ended_client_mutex = PTHREAD_MUTEX_INITIALIZER;

    struct server_args args = {
        .running = true,
        .port = port,
        .expected_clients = expected_clients,
        .ended_clients = 0,
        .clients = clients,
        .clients_mutex = clients_mutex,
        .ended_client_mutex = ended_client_mutex,
        .num_clients = 0,
    };

    pthread_t acceptor_thread;
    if (pthread_create(&acceptor_thread, NULL, client_acceptor, &args) != 0)
    {
        print_err("pthread_create() failed");
    }
    for (;;)
    {
        pthread_mutex_lock(&args.ended_client_mutex);
        int ended_clients = args.ended_clients;
        pthread_mutex_unlock(&args.ended_client_mutex);
        if (ended_clients == args.expected_clients)
        {
            send_end_msg_all(&args);
            break;
        }
    }
    args.running = false;
    pthread_join(acceptor_thread, NULL);

    for (int i = 0; i < expected_clients; i++)
    {
        if (args.clients[i].thread != 0)
        {
            pthread_join(args.clients[i].thread, NULL);
            close(args.clients[i].cfd);
        }
    }
    if (close(args.sfd) == -1)
    {
        perror("close(cfd) failed");
    }

    pthread_mutex_destroy(&args.clients_mutex);
    pthread_mutex_destroy(&args.ended_client_mutex);
    return 0;
}
