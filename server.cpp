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
    bool responded;

    client_data(): inbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG)), outbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG)), 
    inlen(0), outlen(0), responded(false) {}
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
                // std::cout << "read EAGAIN\n";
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
                // std::cout << "write EAGAIN.\n";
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
    std::string s;
    s.assign(cd->outbuf.begin() + HEADER_SIZ, cd->outbuf.begin()+cd->outlen);
    std::cout << "Responding:\t" << s << "\n\n";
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
    std::cout << "\nReceived SIGINT. Exiting with return value: " << signal << "\n";
    std::exit(signal);
}

std::unordered_map<std::string, std::unique_ptr<std::unordered_map<std::string,std::string>>> glob_table;

COMMAND get_command(unsigned data)
{
    switch(data)
    {
        case 0: return COMMAND::CREATE;
        case 1: return COMMAND::READ;
        case 2: return COMMAND::UPSERT;
        case 3: return COMMAND::DELETE;
    }

    return COMMAND::UNKNOWN;
}

std::string_view constexpr REQ_ERROR("Buffer corrupt during transmission.");
std::string_view constexpr REQ_UNKNOWN("Request Invalid.");
std::string_view constexpr TABLE_EXIST("Table already exist.");
std::string_view constexpr TABLE_NOT_EXIST("Table does not exist.");
std::string_view constexpr TABLE_CREATED("Table created.");
std::string_view constexpr KEY_NOT_EXIST("Key does not exist.");
std::string_view constexpr RECORD_UPSERTED("Record inserted/updated.");
std::string_view constexpr RECORD_ERASED("Record deleted.");

inline void dispatch_respond(client_data *cd, std::string_view resp)
{
    auto it = cd->outbuf.begin() + HEADER_SIZ;
    for(char c: resp)
    {
        *(it++) = c;
    }
    *reinterpret_cast<int*>(&cd->outbuf[0]) = resp.length();
    cd->outlen = HEADER_SIZ + resp.length();
}

inline bool is_table_exist(std::string const &tablename)
{
    return glob_table.contains(tablename);
}

inline void respond_create_table(client_data *const cd, std::string const &table_name)
{
    if(is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_EXIST);
        return;
    }

    glob_table[table_name] = std::make_unique<std::unordered_map<std::string,std::string>>();
    dispatch_respond(cd, TABLE_CREATED);
}

inline void respond_read(client_data *const cd, std::string const &table_name, std::string const &key)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    auto &table = glob_table[table_name];
    if(!table->contains(key))
    {
        dispatch_respond(cd, KEY_NOT_EXIST);
        return;
    }

    std::string_view result = (*table)[key];
    dispatch_respond(cd, result);
}

inline void respond_upsert(client_data *const cd, std::string const &table_name, std::string const &key, std::string const &value)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    auto &table = glob_table[table_name];
    (*table)[key] = value;
    dispatch_respond(cd, RECORD_UPSERTED);
}

inline void respond_delete(client_data *const cd, std::string const &table_name, std::string const &key)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    auto &table = glob_table[table_name];
    if(!table->contains(key))
    {
        dispatch_respond(cd, KEY_NOT_EXIST);
        return;
    }

    auto result = table->erase(key);
    dispatch_respond(cd, RECORD_ERASED);
}

void process_request(client_data *cd)
{
    std::span<char> data(cd->inbuf.begin()+HEADER_SIZ, cd->inbuf.begin()+cd->inlen);
    if(data.size() < 1)
    {
        dispatch_respond(cd, REQ_ERROR);
        return;
    }
    unsigned code = std::stoul(std::string(data.begin(), data.begin()+2));
    COMMAND req = get_command(code);
    if(req == COMMAND::UNKNOWN)
    {
        dispatch_respond(cd, REQ_UNKNOWN);
        return;
    }
    std::string tmp(data.begin(), data.end());
    std::cout << "from client: " << tmp << "\n";

    std::string table_name;
    std::string key;

    auto it = data.begin()+2;
    while(it < data.end() && *it != ' ') ++it;
    table_name.assign(data.begin()+2, it);
    auto it2 = ++it;
    while(it2 < data.end() && *it2 != ' ') ++it2;
    key.assign(it, it2);
    std::cout << "table: " << table_name << " key: " << key << "\n";

    if(table_name.back() == ' ') table_name.erase(table_name.end()-1);
    if(key.back() == ' ') key.erase(key.end()-1);

    switch(req)
    {
        case COMMAND::CREATE: respond_create_table(cd, table_name); break;
        case COMMAND::READ: respond_read(cd, table_name, key); break;
        case COMMAND::UPSERT: 
        {
            std::string value;
            auto it3 = ++it2;
            while(it3 < data.end() && *it3 != ' ') ++it3;
            value.assign(it2, it3);
            respond_upsert(cd, table_name, key, value);
        }
        break;
        case COMMAND::DELETE: respond_delete(cd, table_name, key); break;
    }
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
            if(efd == fd && (ev.events & EPOLLIN))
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
                    newev.events = EPOLLIN | EPOLLOUT | EPOLLET;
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
                        else if(ret == -1) continue;
                    }
                    len = *reinterpret_cast<int*>(&cd->inbuf[0]);
                    while((ret = read_until_eagain(clientfd, cd->inbuf, len, HEADER_SIZ)) < len)
                    {
                        if(ret == 0) goto CLOSE;
                        else if(ret == -1) continue;
                    }
                    
                    if(ret == 0)
                    {
                        CLOSE:
                        std::string client_addr_str = print_addr(cd->addr);
                        std::cout << "Client " << client_addr_str << " closed.\n";

                        um.erase(clientfd);
                        close(clientfd);
                        continue;
                    }
                    else 
                    {
                        cd->inlen = ret;
                        cd->responded = false;
                        // assert(ret+HEADER_SIZ == len);
                        // std::cout << "len: " << len << " ret: " << ret << "\n";
                        
                        process_request(cd);
                    }
                }
                if(ev.events & EPOLLOUT && !cd->responded)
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
                    cd->responded = true;
                }
            }
        }
    }

    return 0;
}