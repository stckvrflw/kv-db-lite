#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <iostream>
#include <vector>
#include <sstream>
#include <cstring>
#include <unordered_map>
#include <memory>
#include <csignal>

#include "common.hpp"

extern "C"
{
#include <sys/epoll.h>
}

struct client_data
{
    struct sockaddr_in addr;
    int fd;
    std::vector<char> inbuf;
    size_t inlen;
    std::vector<char> outbuf;
    size_t outlen;

    client_data(): inbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG)), outbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG)), 
    inlen(0), outlen(0) {}
};

static int read_until_eagain(int clientfd, std::vector<char> &inbuf, std::size_t len, int offset)
{
    int i = offset;
    while(i < len)
    {
        ssize_t nread = read(clientfd, inbuf.data() + i, len);
        if(nread == 0)
        {
            return 0;
        }
        else if(nread == -1)
        {
            if(errno == EAGAIN || errno == EWOULDBLOCK)
            {
                std::cout << "read EAGAIN\n";
                return i;
            }
            else 
            {
                return -1;
            }
        }

        i += nread;
    }

    return i;
}

static int write_until_eagain(int clientfd, std::vector<char> &outbuf, std::size_t len, int offset)
{
    int i = offset;
    while(i < len)
    {
        ssize_t nwrite = write(clientfd, outbuf.data() + i, len);
        if(nwrite == -1)
        {
            if(errno == EAGAIN || errno == EWOULDBLOCK)
            {
                std::cout << "write EAGAIN.\n";
                return i;
            }
            else
            {
                return -1;
            }
        }
        i += nwrite;
    }
    
    return i;
}

static void respond_to_client(client_data *cd)
{
    std::string s = "world0";
    s[s.length()-1] = cd->inbuf[cd->inlen-1];
    for(int i = 0; i < s.length(); ++i) cd->outbuf[i+HEADER_SIZ] = s[i];
    *reinterpret_cast<int*>(&cd->outbuf[0]) = 6;
    cd->outlen = s.length()+HEADER_SIZ;

    std::cout << "Responding:\t" << s << "\n";
}

std::string print_addr(struct sockaddr_in const &addr)
{
    uint32_t clientip = ntohl(addr.sin_addr.s_addr);
    uint16_t clientport = ntohs(addr.sin_port);
    std::stringstream ss;
    ss << (clientip >> 24 & 255) << "." << (clientip >> 16 & 255)
    <<"." << (clientip >> 8 & 255) << "." << (clientip & 255) << ":" << clientport;

    return ss.str();
}

void handle_SIGINT(int signal)
{
    std::cout << "\nReceived SIGINT. Exiting.\n";
    std::exit(signal);
}

#define MAX_EVENTS 256
int main()
{
    std::signal(SIGINT, handle_SIGINT);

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
    ev.events = EPOLLIN | EPOLLET;
    if(epoll_ctl(epollfd, EPOLL_CTL_ADD, fd, &ev) == -1)
    {
        die("epoll_add error. " + std::string(__FILE__) + " line: " + std::to_string(__LINE__));
    }
    
    std::unordered_map<int,std::unique_ptr<client_data>> um;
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

                    std::string client_addr_str = print_addr(client_addr);
                    std::cout << "New client: " << client_addr_str << "\n";
                    
                    auto newcd = std::unique_ptr<client_data>(new client_data());
                    newcd->addr = client_addr;
                    newcd->fd = connfd;
                    um[connfd] = std::move(newcd);
                    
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
                client_data *cd = um[clientfd].get();
                if(ev.events & EPOLLIN)
                {
                    int offset = 0;
                    int ret = 0;
                    int len = -1;
                    while((ret = read_until_eagain(clientfd, cd->inbuf, HEADER_SIZ, 0)) < HEADER_SIZ)
                    {
                        if(ret == 0) goto CLOSE;
                        else if(ret == -1) die("error during read until eagain.");
                    }
                    len = ret;
                    while((ret = read_until_eagain(clientfd, cd->inbuf, HEADER_SIZ+len, HEADER_SIZ)) < HEADER_SIZ+len)
                    {
                        if(ret == 0) goto CLOSE;
                        else if(ret == -1) die("error during read until eagain.");
                    }
                    
                    if(ret == 0)
                    {
                        CLOSE:
                        std::string client_addr_str = print_addr(cd->addr);
                        std::cout << "Client " << client_addr_str << " closed.\n";

                        um.erase(clientfd);
                        close(clientfd);
                    }
                    else 
                    {
                        cd->inlen = ret;
                        ev.events = EPOLLOUT | EPOLLET;
                        epoll_ctl(fd, EPOLL_CTL_MOD, clientfd, &ev);
                        
                        std::string cls;
                        cls.assign(cd->inbuf.begin(), cd->inbuf.begin()+cd->inlen);
                        std::cout << "Client sends:\t" << cls << "\n";
                    }
                }
                if(ev.events & EPOLLOUT)
                {
                    respond_to_client(cd);

                    int offset = 0;
                    int ret = -1;
                    while((ret=write_until_eagain(clientfd, cd->outbuf, cd->outlen, offset)) < cd->outlen)
                    {
                        if(ret == -1)
                        {
                            die("error during write_until_eagain.");
                        }
                    }

                    cd->outlen = ret;
                    ev.events = EPOLLIN | EPOLLET;
                    epoll_ctl(fd, EPOLL_CTL_MOD, clientfd, &ev);
                }
            }
        }
    }

    return 0;
}