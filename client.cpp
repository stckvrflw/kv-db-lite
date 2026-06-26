#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <iostream>
#include <vector>
#include <span>
#include <array>

#include "common.hpp"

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

    write_all(fd, buf, HEADER_SIZ);
    std::cout << "Simulating interruption during writing.\n";
    sleep(1);
    write_all(fd, std::span(buf.begin()+HEADER_SIZ, buf.end()), text.length());
    // write_all(fd, buf, HEADER_SIZ+text.length());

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
    std::cout << "Server replied:\t" << fromServer << "\n\n";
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
    addr.sin_port = htons(1234);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int rv = connect(fd, (struct sockaddr const*)(&addr), sizeof(addr));
    if(rv)
    {
        die("connect() failure");
    }

    std::vector<std::string> const prompts =
    {
        "4 NEWTABLE",
        "0 NEWTABLE",
        "0 NEWTABLE",
        "1 NEWTABLE 69",
        "2 NEWTABLE 69 420",
        "1 NEWTABLE 69",
        "1 NEWTABLE 68",
        "1 NEWTABLE",
        "1 NEWTABL3 69",
        "3 NEWTABLE 69",
        "3 NEWTABLE 68"
    };
    std::cout << prompts.size() << "\n";

    for(int i = 0; i < prompts.size(); ++i)
    {
        std::string q = prompts[i];
        try
        {
            query(fd, q);
        }
        catch(const std::exception& e)
        {
            std::cerr << e.what() << '\n';
        }
        
        // sleep(1);
    }
    
    close(fd);

    return 0;
}