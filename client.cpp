#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <iostream>
#include <vector>
#include <span>

extern "C"
{
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/ip.h>
}

#include "common.hpp"

static void die(std::string_view msg)
{
    int err = errno;
    std::string errmsg = "[" + std::to_string(err) + "]";
    std::cerr << errmsg << " " << msg << "\n";

    std::abort();
}

static void query(int fd, std::string_view text)
{
    if(text.length() > K_MAX_MSG) 
    {
        std::cerr << "text larger than buffer. returning.\n";
        return;
    }

    std::vector<char> buf(HEADER_SIZ + K_MAX_MSG, 0);
    *reinterpret_cast<int*>(&buf[0]) = static_cast<int>(text.length());
    std::copy(text.begin(), text.end(), buf.begin() + HEADER_SIZ);

    write_all(fd, buf, HEADER_SIZ + text.length());

    std::cout << "Sent:\t\t" << text << "\n";

    std::vector<char> rdbuf(HEADER_SIZ + K_MAX_MSG, 0);

    read_full(fd, rdbuf, HEADER_SIZ, 0);

    int len = *reinterpret_cast<int*>(&rdbuf[0]);
    if(len > K_MAX_MSG)
    {
        std::string const throwsite = std::string(__FILE__) + " line " + std::to_string(__LINE__);
        throw oversize_exception("Thrown from " + throwsite);
    }

    read_full(fd, rdbuf, len, HEADER_SIZ);
    
    std::string fromServer;
    fromServer.assign(&rdbuf[HEADER_SIZ], len);
    std::cout << "Server replied:\t" << fromServer << "\n";
}

int main(int argc, char *argv[])
{
    if(argc != 2) 
    {
        std::cout << "Need 1 argument (1-9). Exiting";
        return -1;
    }
    int n = std::stoi(argv[1]);
    if(n < 1 || n > 9)
    {
        std::cout << "Argument invalid (1-9). Exiting";
        return -1;
    }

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

    std::string msg = "hello0";
    for(int i = 0; i < n; ++i)
    {
        *(msg.end()-1) = i + '0';
        try
        {
        query(fd, msg);
        }
        catch(std::exception const &e)
        {
            std::cout << e.what() << "\n";
        }
        sleep(1);
    }
    
    close(fd);

    return 0;
}