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

#pragma once

#include <vector>

#include "common.hpp"
#include "responses.hpp"

extern kvdblite::hopscotch_map<int,kvdblite::owning,kvdblite::hopscotch_map<std::string,kvdblite::non_owning>*,std::hash<int>,16,false> glob_table;

namespace kvdblite
{

struct client
{
    struct sockaddr_in addr;
    int fd;
    std::vector<char> inbuf;
    size_t inoffset;
    std::vector<char> outbuf;
    size_t outoffset;
    unsigned nprocessed;
    bool want_write;
    my_timestamp expired;
    responses resp;

    // public:
    client() noexcept(std::is_nothrow_constructible_v<std::vector<char>, std::size_t>)
    : inbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG,-1)), outbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG,-1)), 
    inoffset(0), outoffset(HEADER_SIZ), nprocessed(0), want_write(false), expired(my_timestamp{}), resp(outbuf, outoffset) {}

    client(my_timestamp exp) noexcept(std::is_nothrow_constructible_v<std::vector<char>, std::size_t>)
    : inbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG,-1)), outbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG,-1)), 
    inoffset(0), outoffset(HEADER_SIZ), nprocessed(0), want_write(false), expired(exp), resp(outbuf, outoffset) {}

    inline void flush() noexcept
    {
        *reinterpret_cast<unsigned*>(&outbuf[0]) = nprocessed;
        outbuf[outoffset++] = 0;
        std::cout << "Responding " << nprocessed << " requests.\n" ;
    }

    inline void reset() noexcept
    {
        want_write = false;
        outoffset = HEADER_SIZ;
        inoffset = 0;
        nprocessed = 0;
    }

    int read_until_eagain() noexcept
    {
        while (true)
        {
            if(inoffset >= K_MAX_MSG + HEADER_SIZ) break;

            ssize_t nread = read(fd, inbuf.data() + inoffset, HEADER_SIZ+K_MAX_MSG);
            if(nread == 0)
            {
                return 0;
            }
            else if(nread == -1)
            {
                if(errno == EAGAIN || errno == EWOULDBLOCK)
                {
                    break;
                }
                else 
                {
                    return -1;
                }
            }

            inoffset += nread;
        }

        return inoffset;
    }

    int write_until_eagain(int offset) noexcept
    {
        int i = offset;
        while(i < outoffset)
        {
            ssize_t nwrite = write(fd, outbuf.data() + i, outoffset);
            if(nwrite == -1)
            {
                if(errno == EAGAIN || errno == EWOULDBLOCK)
                {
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

    void dispatch_response(COMMAND command) noexcept
    {
        switch(command)
        {
            case COMMAND::CONN_TIMED_OUT: 
            resp.respond_connection_expired(); break;

            default: 
            std::cerr << "Fatal Error: Unimplemented COMMAND: " << static_cast<int>(command) << ". Exiting.\n";
            std::exit(1); break;
        }

        nprocessed += 1;
    }

    void dispatch_response(COMMAND command, std::span<std::string> args) noexcept
    {
        int table_no = std::stoi(args[0]);
        auto table = glob_table.lookup(table_no);
        int argc = args.size();

        if(!table || !(*table)) [[unlikely]]
        {
            resp.respond_table_not_exist();
            goto DONE;
        }

        switch(command)
        {
            case COMMAND::CREATE:
            if(argc < 1) goto ARG_COUNT_ERR; break;

            case COMMAND::READ:
            case COMMAND::DELETE: 
            case COMMAND::TO_ZSET:
            if(argc < 2) goto ARG_COUNT_ERR; break;

            case COMMAND::UPSERT:
            case COMMAND::ZLOOKUP:
            case COMMAND::ZREM:
            case COMMAND::ZRANK:
            case COMMAND::ZSELECT: 
            if(argc < 3) goto ARG_COUNT_ERR; break;

            case COMMAND::ZADD:
            if(argc < 4) goto ARG_COUNT_ERR; break;

            case COMMAND::ZQUERY:
            if(argc < 6) goto ARG_COUNT_ERR; break;
    
            default: 
            resp.respond_unknown_request(); goto DONE; break;
        }

        switch(command)
        {
            case COMMAND::CREATE    : resp.respond_create_table(*table); break;
            case COMMAND::READ      : resp.respond_read(*table, args[1]); break;
            case COMMAND::UPSERT    : resp.respond_upsert(*table, table_no, args[1], args[2]); break;
            case COMMAND::DELETE    : resp.respond_delete(*table, args[1]); break;

            case COMMAND::TO_ZSET   : resp.respond_to_zset(*table, table_no, args[1]); break;
            case COMMAND::ZADD      : resp.respond_zset_zadd(*table, args[1], args[2], args[3]); break;
            case COMMAND::ZLOOKUP   : resp.respond_zset_zlookup(*table, args[1], args[2]); break;
            case COMMAND::ZREM      : resp.respond_zset_zrem(*table, args[1], args[2]); break;
            case COMMAND::ZQUERY    : resp.respond_zset_zquery(*table, args[1], args[2], args[3], args[4], args[5]); break;
            case COMMAND::ZRANK     : resp.respond_zset_zrank(*table, args[1], args[2]); break;
            case COMMAND::ZSELECT   : resp.respond_zset_zselect(*table, args[1], args[2]); break;

            default: std::unreachable(); break;
        }

        if(false)
        {
            ARG_COUNT_ERR:
            resp.respond_arg_count_error();
        }

        DONE:
        nprocessed += 1;
    }
};

}