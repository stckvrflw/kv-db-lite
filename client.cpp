/*
MIT License

Copyright (c) 2026 Petrus E Manurung

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/

#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <iostream>
#include <vector>
#include <span>
#include <array>

#include "common.hpp"

static void query_pipelined(int fd, std::vector<std::string> const &texts)
{
    int totalbytes = sizeof(int) * texts.size() + HEADER_SIZ;
    for(auto &s: texts) totalbytes += s.length();
    
    if(totalbytes > K_MAX_MSG)
    {
        std::cerr << "text larger than buffer. returning.\n";
        return;
    }
    int nreqs = texts.size();
    std::cout << "bytecount: " << totalbytes << "\n";
    std::cout << "nrequest: " << nreqs << '\n'; 
    std::vector<char> buf(HEADER_SIZ + K_MAX_MSG, 0);
    *reinterpret_cast<int*>(&buf[0]) = nreqs;
    int i = HEADER_SIZ;
    for(auto &s: texts)
    {
        *reinterpret_cast<int*>(&buf[i]) = (int)s.length();
        i += sizeof(int);
        std::copy(s.begin(),s.end(), buf.begin()+i);
        i += s.length();
    }

    // write_all(fd, buf, HEADER_SIZ);
    // std::cout << "Simulating interruption during writing.\n";
    // sleep(1);
    // write_all(fd, std::span(buf.begin()+HEADER_SIZ, buf.end()), buf.size()-HEADER_SIZ);
    write_all(fd, buf, totalbytes);

    std::vector<char> rdbuf(HEADER_SIZ + K_MAX_MSG, -1);
    read_full(fd, rdbuf, HEADER_SIZ + K_MAX_MSG, 0);
    
    unsigned nresp = *reinterpret_cast<int*>(&rdbuf[0]);
    std::vector<std::string> resps(nresp, std::string());
    std::cout << "nresps: " << nresp << '\n';
    int j = HEADER_SIZ;
    for(int k = 0; k < nresp; ++k)
    {
        if(j >= K_MAX_MSG+HEADER_SIZ) break;
        int strlen = *reinterpret_cast<int*>(&rdbuf[j]);
        j += 4;
        if(j >= K_MAX_MSG+HEADER_SIZ) break;

        resps[k].assign(rdbuf.begin()+j, rdbuf.begin()+j+strlen);
        j+=strlen;
    }

    for(auto const &resp: resps)
    {
        std::cout << resp << "\n";
    }
}

int main(int argc, char *argv[])
{
    // if(argc != 2) 
    // {
    //     std::cout << "Need 1 argument (1-9). Exiting";
    //     return -1;
    // }
    // int n = std::stoi(argv[1]);
    // if(n < 1 || n > 9)
    // {
    //     std::cout << "Argument invalid (1-9). Exiting";
    //     return -1;
    // }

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

    // sleep(2); // test for server timeout

    std::vector<std::string> const prompts =
    {
        "99 0",
        "0 0",
        "0 0",
        "1 0 69",
        "2 0 69 420",
        "1 0 69",
        "1 0 68",
        "1 0",
        "1 -1 69",
        "3 0 69",
        "3 0 68",
        "2 0 69 225",
        "1 0 69",
        "2 1 random_string random_value",
        "1 1 random_string"
    };

    query_pipelined(fd, prompts);
    
    std::cout << "\n\n";

    std::vector<std::string> const prompt_zset = 
    {
        "4 0",
        "4 0 69",
        "5 0 69 0.1 bart",
        "5 0 69 0.2 lisa",
        "5 0 69 0.3 homer",
        "5 16 69 0.3 homer",
        "6 0 69 lisa",
        "7 0 69 lisa",
        "6 0 69 lisa",
        "8 0 69 0.1 bart 0 2",
        "9 0 69 homer",
        "10 0 69 1",
        "8 0 69 0.4 apu 0 5",
        "10 0 69 -1",
        "10 0 69 3"
    };

    query_pipelined(fd, prompt_zset);
    
    close(fd);

    return 0;
}