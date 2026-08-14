#pragma once

#include <cassert>
#include <vector>
#include <span>
#include <iostream>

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

#define offset_of(class, field) \
    (reinterpret_cast<unsigned long long>(&((class*)0)->field))

#define container_of(class,sentinel,ptr) \
    ((class*)((char*)ptr-offset_of(class,sentinel)))

#define get_field(class,sentinel,ptr,field) \
    (((class*)((char*)ptr-offset_of(class,sentinel)))->field)

enum class COMMAND
{
    CREATE,
    READ,
    UPSERT,
    DELETE,
    TO_ZSET,
    ZADD,
    ZLOOKUP,
    ZREM,
    ZQUERY,
    ZRANK,
    ZSELECT,
    UNKNOWN
};

constexpr std::size_t cache_line_size = std::hardware_constructive_interference_size;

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
    while(i < n)
    {
        ssize_t rv = read(fd, &rdbuf[i], n);
        if(rv <= 0 || errno == EAGAIN || errno == EWOULDBLOCK) 
        {
            return rv;
        }

        i += rv;
        if(rdbuf[i-1] == 0) return rv;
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