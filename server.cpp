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
#include <functional>

#include "common.hpp"
#include "hash_table.hpp"
#include "rbtree.hpp"

extern "C"
{
#include <sys/epoll.h>
}

struct client_data
{
    struct sockaddr_in addr;
    int fd;
    std::vector<char> inbuf;
    size_t inoffset;
    std::vector<char> outbuf;
    size_t outoffset;
    unsigned nprocessed;
    bool want_write;

    client_data(): inbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG,-1)), outbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG,-1)), 
    inoffset(0), outoffset(HEADER_SIZ), nprocessed(0), want_write(false) {}
};

static int read_until_eagain(int clientfd, std::vector<char> &inbuf, size_t &offset)
{
    while (true)
    {
        if(offset >= K_MAX_MSG + HEADER_SIZ) break;

        ssize_t nread = read(clientfd, inbuf.data() + offset, HEADER_SIZ+K_MAX_MSG);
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

        offset += nread;
    }

    return offset;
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
    *reinterpret_cast<unsigned*>(&cd->outbuf[0]) = cd->nprocessed;
    cd->outbuf[cd->outoffset++] = 0;
    std::cout << "Responding " << cd->nprocessed << " requests.\n" ;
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

template<class K, class V>
struct Entry
{
    K key;
    V value;
    rbnode rbn;
    hashtnode htn;

    Entry() = default;
    Entry(K key): key(key) {htn.hashval = std::hash<K>{}(key);}
    Entry(K key, V value): key(key), value(value) {htn.hashval = std::hash<K>{}(key);}
};

template<class E>
__attribute__((always_inline))
inline bool kcompeq(hashtnode *a, hashtnode *b)
{
    if(!a || a->hashval != b->hashval) return false;
    return get_field(E,htn,a,key) == get_field(E,htn,b,key);
};

using entry = Entry<std::string, std::string>;

std::unordered_map<std::string, hopscotch_map<std::function<bool(hashtnode*,hashtnode*)>>*> glob_table;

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
std::string_view constexpr ERR_MISC("Error during operation.");

inline void dispatch_respond(client_data *cd, std::string_view resp)
{
    auto it = cd->outbuf.begin() + cd->outoffset;
    *reinterpret_cast<int*>(&(*it)) = resp.length();
    std::copy(resp.begin(), resp.end(), it + HEADER_SIZ);
    
    cd->outoffset += HEADER_SIZ + resp.length();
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

    std::function<bool(hashtnode*,hashtnode*)> comp = kcompeq<Entry<std::string,std::string>>;

    auto hm = new hopscotch_map(1, comp);
    glob_table[table_name] = hm;
    dispatch_respond(cd, TABLE_CREATED);
}

inline void respond_read(client_data *const cd, std::string const &table_name, std::string const &key)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    entry proxy(key);

    auto &table = glob_table[table_name];
    auto found = table->lookup(&proxy.htn);
    if(!found)
    {
        dispatch_respond(cd, KEY_NOT_EXIST);
        return;
    }

    std::string_view result = get_field(entry,htn,found,value);
    dispatch_respond(cd, result);
}

inline void respond_upsert(client_data *const cd, std::string const &table_name, std::string const &key, std::string const &value)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    entry *newentry = new entry(key, value);

    auto &table = glob_table[table_name];
    auto inserted = table->insert(&newentry->htn);
    if(inserted && inserted != &newentry->htn) // update
    {
        get_field(entry,htn,inserted,value) = value;
        delete newentry;
    }

    if(inserted)
    dispatch_respond(cd, RECORD_UPSERTED);
    else
    dispatch_respond(cd, ERR_MISC);
}

inline void respond_delete(client_data *const cd, std::string const &table_name, std::string const &key)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    entry proxy(key);

    auto &table = glob_table[table_name];
    auto deleted = table->remove(&proxy.htn);
    if(deleted)
    dispatch_respond(cd, RECORD_ERASED);
    else
    dispatch_respond(cd, KEY_NOT_EXIST);
}

void process_remaining_reqs(client_data *const cd)
{
    unsigned nreqs = *reinterpret_cast<unsigned*>(&cd->inbuf[0]);
    std::vector<std::string> reqs(nreqs, std::string());

    int j = HEADER_SIZ;
    for(int i = 0; i < nreqs; ++i)
    {
        if(j >= K_MAX_MSG+HEADER_SIZ) break;
        int strlen = *reinterpret_cast<int*>(&cd->inbuf[j]);
        j += 4;
        if(j >= K_MAX_MSG+HEADER_SIZ) break;

        reqs[i].assign(cd->inbuf.begin()+j, cd->inbuf.begin()+j+strlen);
        j+=strlen;
    }
    
    for(auto const &req: reqs)
    {
        std::vector<std::string> v;
        v.reserve(4);
        std::stringstream ss(req);
        std::string word;
        while(ss >> word) v.push_back(word);

        auto comm = get_command(std::stoul(v[0]));

        switch(comm)
        {
            case COMMAND::CREATE: respond_create_table(cd, v[1]); break;
            case COMMAND::READ: respond_read(cd, v[1], v[2]); break;
            case COMMAND::UPSERT: respond_upsert(cd, v[1], v[2], v[3]); break;
            case COMMAND::DELETE: respond_delete(cd, v[1], v[2]); break;
            case COMMAND::UNKNOWN: dispatch_respond(cd, REQ_UNKNOWN); break;
        }

        cd->nprocessed += 1;
    }

    cd->want_write = true;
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
    
    std::cout << "Using hopscotch hash table.\n"; 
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
                    int ret = read_until_eagain(clientfd, cd->inbuf, cd->inoffset);
                    
                    if(ret == 0 || ret == -1)
                    {
                        if(ret == -1) std::cout << "Error on read." << "\n";
                        std::string client_addr_str = print_addr(cd->addr);
                        std::cout << "Client " << client_addr_str << " closed.\n";

                        um.erase(clientfd);
                        close(clientfd);
                        continue;
                    }
                    
                    process_remaining_reqs(cd);
                }
                if(ev.events & EPOLLOUT && cd->want_write)
                {
                    respond_to_client(cd);

                    int ret = -1;
                    while((ret=write_until_eagain(clientfd, cd->outbuf, cd->outoffset, 0)) < cd->outoffset)
                    {
                        if(ret == -1)
                        {
                            std::cout << "error during write_until_eagain.\n";
                            um.erase(clientfd);
                            close(clientfd);
                            break;
                        }
                    }
                    std::cout << "Finished responding.\n";

                    if(ret != -1) cd->want_write = false;
                }
            }
        }
    }

    return 0;
}