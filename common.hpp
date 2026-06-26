#pragma once

#include <cassert>
#include <vector>
#include <span>

extern "C"
{
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/ip.h>
#include <fcntl.h>
}

#include "exception.hpp"

#define K_MAX_MSG 4096
#define HEADER_SIZ 4

enum class COMMAND
{
    CREATE,
    READ,
    UPSERT,
    DELETE,
    UNKNOWN
};


static void die(std::string_view msg)
{
    int err = errno;
    std::string errmsg = "[" + std::to_string(err) + "]";
    std::cerr << errmsg << " " << msg << "\n";

    std::abort();
}

static void msg(std::string_view msg)
{
    std::cerr << msg << "\n";
}

static int set_nonblock(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if(flags == -1)
    {
        die("fcntl get error.");
        return -1;
    }
    if(fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1)
    {
        die("fcntl set error.");
        return -1;
    }
    return 0;
}

static int read_full(int fd, std::vector<char> &rdbuf, std::size_t n, std::size_t offset)
{
    int i = offset;
    while(n > 0)
    {
        ssize_t rv = read(fd, &rdbuf[i], n);
        if(rv <= 0) 
        {
            return rv;
        }

        assert(static_cast<std::size_t>(rv) <= n);
        n -= static_cast<std::size_t>(rv);
        i += rv;
    }

    return 1;
}

static int write_all(int fd, std::span<char> buf, std::size_t n)
{
    int i = 0;
    while(n > 0)
    {
        ssize_t wv = write(fd, &buf[i], n);
        if(wv <= 0)
        {
            return wv;
        }

        assert(static_cast<std::size_t>(wv) <= n);
        n -= static_cast<std::size_t>(wv);

        i += wv;
    }

    return 1;
}