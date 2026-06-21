#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <iostream>
#include <vector>
#include <sstream>
#include <cstring>
#include <unordered_map>
#include "common.hpp"

extern "C"
{
#include <sys/epoll.h>
}

struct client_data
{
    struct sockaddr_in addr;
    int fd;
};

static int one_request(int connfd)
{
    std::vector<char> buf(HEADER_SIZ + K_MAX_MSG, 0);

    int ret = read_full(connfd, buf, HEADER_SIZ, 0);
    if(ret <= 0) return ret;

    int len = *reinterpret_cast<int*>(&buf[0]);
    if(len > K_MAX_MSG)
    {
        std::string const throwsite = std::string(__FILE__) + " line " + std::to_string(__LINE__);
        throw oversize_exception("Thrown from " + throwsite);
    }

    ret = read_full(connfd, buf, len, HEADER_SIZ);
    if(ret <= 0) return ret;

    std::string fromClient;
    fromClient.assign(&buf[HEADER_SIZ], len);
    
    std::cout << "Client sends:\t" << fromClient << "\n";

    std::string reply;
    reply += "world";
    reply += fromClient.back();
    std::vector<char> wbuf(HEADER_SIZ + K_MAX_MSG, 0);
    std::cout << "Replying:\t" << reply << "\n";
    *reinterpret_cast<int*>(&wbuf[0]) = static_cast<int>(reply.length());
    std::copy(reply.begin(), reply.end(), wbuf.begin() + HEADER_SIZ);

    ret = write_all(connfd, wbuf, HEADER_SIZ + reply.length());
    if(ret <= 0) return ret;

    return 1;
}

static void do_something(int connfd)
{
    int constexpr siz = 64;
    std::vector<char> rbuf(siz, 0);

    ssize_t n = read(connfd, &rbuf[0], rbuf.size()-1);
    if(n < 0)
    {
        msg("read() failure.");
        return;
    }

    std::string fromClient;
    fromClient.assign(&rbuf[0], n);
    std::cout << "Client sends: " << fromClient << "\n";

    std::string wbuf = "world";
    write(connfd, wbuf.c_str(), wbuf.length());
}

#define MAX_EVENTS 256
int main()
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if(fd < 0)
    {
        die("socket() failure.");
    }

    int val = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &val, sizeof(val));
    set_nonblock(fd);

    struct sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(1234);
    addr.sin_addr.s_addr = htonl(0);
    int rv = bind(fd, (struct sockaddr const*)(&addr), sizeof(addr));
    if(rv)
    {
        die("bind() failure.");
    }

    rv = listen(fd, SOMAXCONN);
    if(rv)
    {
        die("listen() failure.");
    }

    int epollfd = epoll_create1(0);
    std::vector<struct epoll_event> evs(MAX_EVENTS);
    std::memset(evs.data(), 0, sizeof(struct epoll_event)*MAX_EVENTS);
    
    struct epoll_event ev;
    ev.data.fd = fd;
    ev.events = EPOLLIN;
    if(epoll_ctl(epollfd, EPOLL_CTL_ADD, fd, &ev) == -1)
    {
        die("epoll_add error. " + std::string(__FILE__) + " line: " + std::to_string(__LINE__));
    }
    
    std::unordered_map<int,struct sockaddr_in> um;
    while(true)
    {
        int neventsready = epoll_wait(epollfd, evs.data(), MAX_EVENTS, 1000);
        for(int i = 0; i < neventsready; ++i)
        {
            auto &ev = evs[i];
            int efd = ev.data.fd;
            if(efd == fd && (ev.events & EPOLLIN == EPOLLIN))
            {
                while(true)
                {
                    struct sockaddr_in client_addr {};
                    socklen_t addrlen = sizeof(client_addr);
                    int connfd = accept(fd, (struct sockaddr *)(&client_addr), &addrlen);
                    if(connfd < 0)
                    {
                        if(errno == EAGAIN || errno == EWOULDBLOCK)
                        {
                            break;
                        }
                        else
                        {
                            msg("accept.");
                            break;
                        }
                    }
                    set_nonblock(connfd);

                    uint32_t clientip = ntohl(client_addr.sin_addr.s_addr);
                    uint16_t clientport = ntohs(client_addr.sin_port);
                    std::stringstream ss;
                    ss << (clientip >> 24 & 255) << "." << (clientip >> 16 & 255)
                    <<"." << (clientip >> 8 & 255) << "." << (clientip & 255) << ":" << clientport;
                    std::cout << "New client: " << ss.str() << "\n";
                    um[connfd] = client_addr;
                    struct epoll_event newev;
                    newev.data.fd = connfd;
                    newev.events = EPOLLIN | EPOLLET;
                    if(epoll_ctl(epollfd, EPOLL_CTL_ADD, connfd, &newev) == -1)
                    {
                        msg("error registering client event.");
                        close(connfd);
                    }
                }
            }
            else
            {
                int clientfd = efd;
                int ret = one_request(clientfd);
                if(ret <= 0)
                {
                    auto &addr = um[clientfd];
                    uint32_t clientip = ntohl(addr.sin_addr.s_addr);
                    uint16_t clientport = ntohs(addr.sin_port);
                    std::stringstream ss;
                    ss << (clientip >> 24 & 255) << "." << (clientip >> 16 & 255)
                    <<"." << (clientip >> 8 & 255) << "." << (clientip & 255) << ":" << clientport;

                    std::cout << "Client " << ss.str() << " closed.\n";
                    um.erase(clientfd);
                    close(clientfd);
                }
            }
        }
    }

    return 0;
}