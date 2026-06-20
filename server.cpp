#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <iostream>
#include <vector>

extern "C"
{
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/ip.h>
}

#include "common.hpp"

static void msg(std::string_view msg)
{
    std::cerr << msg << "\n";
}

static void die(std::string_view msg)
{
    int err = errno;
    std::string errmsg = "[" + std::to_string(err) + "]";
    std::cerr << errmsg << " " << msg << "\n";

    std::abort();
}

static void one_request(int connfd)
{
    std::vector<char> buf(HEADER_SIZ + K_MAX_MSG, 0);

    read_full(connfd, buf, HEADER_SIZ, 0);

    int len = *reinterpret_cast<int*>(&buf[0]);
    if(len > K_MAX_MSG)
    {
        std::string const throwsite = std::string(__FILE__) + " line " + std::to_string(__LINE__);
        throw oversize_exception("Thrown from " + throwsite);
    }

    read_full(connfd, buf, len, HEADER_SIZ);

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

    write_all(connfd, wbuf, HEADER_SIZ + reply.length());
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

int main()
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if(fd < 0)
    {
        die("socket() failure.");
    }

    int val = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &val, sizeof(val));

    struct sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port = ntohs(1234);
    addr.sin_addr.s_addr = ntohl(0);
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

    
    while(true)
    {
        struct sockaddr_in client_addr {};
        socklen_t addrlen = sizeof(client_addr);
        int connfd = accept(fd, (struct sockaddr *)(&client_addr), &addrlen);
        if(connfd < 0)
        {
            continue;
        }

        while(true)
        {
            try
            {
                one_request(connfd);
            }
            catch(std::exception const &e)
            {
                std::cout << e.what() << "\n";
                std::cout << "Assuming client finished.\n";
                break;
            }
        }
        close(connfd);
    }

    return 0;
}