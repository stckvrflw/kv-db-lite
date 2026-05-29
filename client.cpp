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

static void die(std::string_view msg)
{
    int err = errno;
    std::string errmsg = "[" + std::to_string(err) + "]";
    std::cerr << errmsg << " " << msg << "\n";

    std::abort();
}

int main()
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if(fd < 0)
    {
        die("socket() failure.");
    }

    struct sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port = ntohs(1234);
    addr.sin_addr.s_addr = ntohl(INADDR_LOOPBACK);
    int rv = connect(fd, (struct sockaddr const*)(&addr), sizeof(addr));
    if(rv)
    {
        die("connect() failure");
    }

    std::string msg = "hello";
    write(fd, msg.c_str(), msg.length());

    int constexpr siz = 64;
    std::vector<char> rbuf(siz, 0);
    
    ssize_t n = read(fd, &rbuf[0], rbuf.size()-1);
    if(n < 0)
    {
        die("read() failure");
    }

    std::string fromServer;
    fromServer.assign(&rbuf[0], n);
    std::cout << "server sends: " << fromServer << "\n";
    close(fd);

    return 0;
}