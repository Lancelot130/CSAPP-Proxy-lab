#include <stdio.h>
#include "csapp.h"

/* Recommended max cache and object sizes */
#define MAX_CACHE_SIZE 1049000
#define MAX_OBJECT_SIZE 102400

/* You won't lose style points for including this long line in your code */
static const char *user_agent_hdr = "User-Agent: Mozilla/5.0 (X11; Linux x86_64; rv:10.0.3) Gecko/20120305 Firefox/10.0.3\r\n";

void doit(int connfd);
void parse_url(char *url, char *hostname, char *port, char *path);
void *worker(void *connfd_ptr);

int main(int argc, char **argv)
{
    int listenfd, connfd;
    struct sockaddr_storage clientaddr;         // 客户端 IP 与端口信息登记表
    socklen_t clientlen = sizeof(clientaddr);   // 最大写入字节数

    if (argc != 2)
    {
        fprintf(stderr, "usage: %s <port>\n", argv[0]);
        exit(1);
    }

    signal(SIGPIPE, SIG_IGN);       // 忽略 SIGPIPE，防止单线程卡死误杀其它线程

    listenfd = open_listenfd(argv[1]);      // 创建监听描述符

    if (listenfd < 0)
    {
        fprintf(stderr, "Fail to open listenfd.\n");
        exit(1);
    }

    for (;;)
    {
        connfd = accept(listenfd, (SA *)&clientaddr, &clientlen);       // 接收客户端请求，返回已连接描述符

        if (connfd < 0)
        {
            fprintf(stderr, "A failed connection.\n");
            continue;
        }

        int *tmp = malloc(sizeof(int));

        if (tmp == NULL)
        {
            close(connfd);
            fprintf(stderr, "malloc failed.");
            continue;
        }

        int *connfd_ptr = tmp;
        *connfd_ptr = connfd;

        /*创建子线程，子线程从函数 worker 开始*/
        pthread_t tid;

        if (pthread_create(&tid, NULL, worker, connfd_ptr) != 0)        // pthread_create 这个函数的使用有点复杂啊
        {
            free(connfd_ptr);
            close(connfd);
            fprintf(stderr, "create thread failed.");
            continue;
        }

        /*将新线程设置为分离状态，不用由其它线程手动回收其资源*/
        pthread_detach(tid);
    }

    printf("%s", user_agent_hdr);
    return 0;
}

void doit(int connfd)
{
    char buf[MAXLINE], method[MAXLINE], url[MAXLINE], version[MAXLINE];
    rio_t rio;          // Roubust I/O 结构体，提供 8kb 缓冲区，一次性读取客户端请求

    Rio_readinitb(&rio, connfd);
    Rio_readlineb(&rio, buf, MAXLINE);

    sscanf(buf, "%s %s %s", method, url, version);

    if (strcasecmp(method, "GET") != 0)         // strcasecmp 不严格判断大小写
    {
        fprintf(stderr, "Invalid method.\n");
        return;
    }

    char hostname[MAXLINE], port[MAXLINE], path[MAXLINE];
    int serverfd;

    parse_url(url, hostname, port, path);

    serverfd = open_clientfd(hostname, port);       // 与服务器创建连接
    if (serverfd < 0)
    {
        fprintf(stderr, "Connection to %s:%s failed.\n", hostname, port);
        return;
    }

    /*转发请求和必需报头*/
    sprintf(buf, "GET %s HTTP/1.0\r\n", path);
    Rio_writen(serverfd, buf, strlen(buf));
    Rio_writen(serverfd, user_agent_hdr, strlen(user_agent_hdr));
    Rio_writen(serverfd, "Connection: close\r\n", strlen("Connection: close\r\n"));
    Rio_writen(serverfd, "Proxy-Connection: close\r\n", strlen("Proxy-Connection: close\r\n"));

    int saw_host = 0;

    /*发送其余请求头，且过滤已转发请求（除了 "Host:"，要保留并应用客户端提供的 Host）*/
    for(;;)
    {
        Rio_readlineb(&rio, buf, MAXLINE);

        if (strcmp(buf, "\r\n") == 0)
        {
            break;
        }

        if (strncasecmp(buf, "Connection:", strlen("Connection:")) == 0 ||
            strncasecmp(buf, "Proxy-Connection:", strlen("Proxy-Connection:")) == 0 ||
            strncasecmp(buf, "User-Agent:", strlen("User-Agent:")) == 0)
        continue;

        if (strncasecmp(buf, "Host:", strlen("Host:")) == 0)
        {
            saw_host = 1;
        }

        Rio_writen(serverfd, buf, strlen(buf));
    }

    if (!saw_host)
    {
        sprintf(buf, "Host: %s\r\n", hostname);
        Rio_writen(serverfd, buf, strlen(buf));
    }

    Rio_writen(serverfd, "\r\n", 2);

    rio_t server_rio;       // 新的缓冲槽，接收 serverfd 服务器的响应信息
    size_t n;

    Rio_readinitb(&server_rio, serverfd);

    /*把服务器响应发回给客户端*/
    for(;(n = Rio_readnb(&server_rio, buf, MAXLINE)) > 0;)
    {
        Rio_writen(connfd, buf, n);
    }

    close(serverfd);
}

void parse_url(char *url, char *hostname, char *port, char *path)
{
    strcpy(port, "80");
    strcpy(path, "/");
    char *host_start = url;
    char *head_ret = strstr(url, "http://");
    int len;

    if (head_ret != NULL)
    {
        host_start = head_ret + 7;
    }

    strcpy(hostname, host_start);

    char *port_ret = strchr(host_start, ':');
    char *path_ret = strchr(host_start, '/');

    if (port_ret != NULL)
    {
        strcpy(port, port_ret + 1);

        len = port_ret - host_start;
        strncpy(hostname, host_start, len);
        hostname[len] = '\0';       // strncpy 不会在字符串末尾自动补 '\0'

        if (path_ret != NULL)
        {
            strcpy(path, path_ret);

            len = path_ret - (port_ret + 1);
            strncpy(port, port_ret + 1, len);
            port[len] = '\0';
        }

        return;
    }

    if (path_ret != NULL)
    {
        strcpy(path, path_ret);

        len = path_ret - host_start;
        strncpy(hostname, host_start, len);
        hostname[len] = '\0';
    }

    return;
}

void *worker(void *connfd_ptr)
{
    int this_connfd = *(int *)connfd_ptr;
    free(connfd_ptr);

    doit(this_connfd);
    close(this_connfd);
    return NULL;
}