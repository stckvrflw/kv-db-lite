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

#include <string>
#include <iostream>
#include <vector>
#include <sstream>
#include <cstring>
#include <csignal>
#include <shared_mutex>
#include <mutex>

#include "common.hpp"
#include "client.hpp"
#include "hash_table.hpp"
#include "ttl.hpp"
#include "Entry.hpp"
#include "mempool.hpp"
#include "threadpool.hpp"

extern "C"
{
#include <sys/epoll.h>
}

std::int64_t volatile global_now; 
kvdblite::timer<kvdblite::Entry_ttl_counter> entry_expiration_watchdog;
kvdblite::hopscotch_map<int,kvdblite::owning,kvdblite::glob_table_value_type*,std::hash<int>,16,false> glob_table(16);
kvdblite::hopscotch_map<kvdblite::entry*,kvdblite::owning,char> entry_table_assoc(1);
kvdblite::mempool<kvdblite::entry> entry_pool(1024);


std::mutex entry_expiration_watchdog_mu;
std::shared_mutex entry_table_assoc_mu;
std::mutex entry_pool_mu;

#ifndef TASK_QUEUE_NWORKERS 
#define TASK_QUEUE_NWORKERS 4
#endif
static_assert(TASK_QUEUE_NWORKERS > 0 && TASK_QUEUE_NWORKERS <= 15);
kvdblite::threadpool task_queue(TASK_QUEUE_NWORKERS);

COMMAND get_command(unsigned data)
{
    switch(data)
    {
        case 0: return COMMAND::CREATE; break;
        case 1: return COMMAND::READ; break;
        case 2: return COMMAND::UPSERT; break;
        case 3: return COMMAND::DELETE; break;
        case 4: return COMMAND::TO_ZSET; break;

        case 5: return COMMAND::ZADD; break;
        case 6: return COMMAND::ZLOOKUP; break;
        case 7: return COMMAND::ZREM; break;
        case 8: return COMMAND::ZQUERY; break;
        case 9: return COMMAND::ZRANK; break;
        case 10: return COMMAND::ZSELECT; break;

        default: return COMMAND::UNKNOWN; break;
    }

    std::unreachable();
}

void process_remaining_reqs(kvdblite::client *const c)
{
    unsigned nreqs = *reinterpret_cast<unsigned*>(&c->inbuf[0]);
    std::vector<std::string> reqs(nreqs, std::string());
 
    int j = HEADER_SIZ;
    for(int i = 0; i < nreqs; ++i)
    {
        if(j >= K_MAX_MSG+HEADER_SIZ) break;
        int strlen = *reinterpret_cast<int*>(&c->inbuf[j]);
        j += 4;
        if(j >= K_MAX_MSG+HEADER_SIZ) break;

        reqs[i].assign(c->inbuf.begin()+j, c->inbuf.begin()+j+strlen);
        j+=strlen;
    }
    
    std::array<std::string, 7> args;
    std::string arg;
    for(auto const &req: reqs)
    {
        std::stringstream ss(req);

        int argc = 0;
        while((argc < 7) && (ss >> arg))
        arg.swap(args[argc++]);

        auto command = get_command(std::stoul(args[0]));
        c->dispatch_response(command, {args.begin()+1, args.begin() + argc});
    }

    c->want_write = true;
}

void handle_SIGINT(int signal)
{
    std::cout << "\nReceived SIGINT. Exiting with return value: " << signal << "\n";
    []()
    {
        for(int i = 0; i < 16; ++i) 
        {
            auto table = glob_table.lookup(i);
            delete *table;
        }
        return 0;
    }();
    std::exit(signal);
}

#define MAX_EVENTS 256
#define CONN_TIMEOUT 3000ms
int main()
{
    std::signal(SIGINT, handle_SIGINT);
    []()
    {
        for(int i = 0; i < 16; ++i) 
        {
            kvdblite::glob_table_value_type *tmp = new kvdblite::glob_table_value_type();
            glob_table.insert(std::pair{i, tmp});
        }
        return 0;
    }();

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
    
    kvdblite::timer timekeeper = kvdblite::timer();
    kvdblite::hopscotch_map<int> um(1);
    std::vector<int> processed;
    processed.reserve(MAX_EVENTS);

    std::vector<std::future<int>> pending_tasks;
    pending_tasks.reserve(4096);
    while(true)
    {
        kvdblite::my_timestamp ts_now = std::chrono::steady_clock::now();
        // global_now = std::chrono::duration_cast<std::chrono::milliseconds>(ts_now.time_since_epoch()).count();
        int epolltimeout = -1;
        kvdblite::my_timestamp next_deadline {};
        if(!timekeeper.empty())
        {
            auto get_duration_to = [&ts_now](kvdblite::my_timestamp const &future) __attribute__((always_inline)) -> int
            {
                return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::duration<double,std::milli>(future-ts_now))
                .count();
            };

            next_deadline = timekeeper.next_deadline();
            epolltimeout = std::max(get_duration_to(next_deadline), epolltimeout);
        }

        // Blocking
        int neventsready = epoll_wait(epollfd, evs.data(), MAX_EVENTS, epolltimeout);
        // Blocking

        ts_now = std::chrono::steady_clock::now();
        global_now = std::chrono::duration_cast<std::chrono::milliseconds>(ts_now.time_since_epoch()).count();

        if(next_deadline != kvdblite::my_timestamp{} && ts_now >= next_deadline) timekeeper.advance();
        while(!entry_expiration_watchdog.empty() && ts_now >= entry_expiration_watchdog.next_deadline()) 
        {
            auto delete_list = entry_expiration_watchdog.advance();
            // pending_tasks.push_back(task_queue.submit(purge_entries, delete_list));
            auto purge_entries = [delete_list]()
            {
                auto tn = delete_list;
                while(tn)
                {
                    auto next = tn->next;
                    kvdblite::entry *e = container_of(kvdblite::entry,timer_node,tn);
                    std::optional<char> table_no;

                    {
                    std::unique_lock<std::shared_mutex> lg(entry_table_assoc_mu);
                    table_no = *entry_table_assoc.lookup(e);
                    if(!table_no.has_value())
                    {
                        tn = next;
                        continue;
                    }
                    assert(entry_table_assoc.remove(e));
                    }

                    kvdblite::glob_table_value_type *gv = glob_table.lookup(*table_no).value();
                    auto &table = gv->table;

                    {
                    std::unique_lock<std::shared_mutex> lg(gv->table_mu);
                    table.remove(&e->key);
                    }

                    {
                    std::lock_guard<std::mutex> lg(entry_pool_mu);
                    entry_pool.destroy(e);
                    }

                    tn = next;
                }

                return 0;
            };
            task_queue.submit(purge_entries);
        }

        auto delete_client = [&um,&epollfd](int clientfd)__attribute__((always_inline))
        {
            auto k = um.remove(&clientfd);
            delete container_of(kvdblite::client,fd,k);
            epoll_ctl(epollfd, EPOLL_CTL_DEL, clientfd, nullptr);
            close(clientfd);
        };

        for(int i = 0; i < neventsready; ++i)
        {
            auto print_addr = [](struct sockaddr_in const &addr) __attribute__((always_inline))
            {
                uint32_t clientip = ntohl(addr.sin_addr.s_addr);
                uint16_t clientport = ntohs(addr.sin_port);
                std::stringstream ss;
                ss << (clientip >> 24 & 255) << "." << (clientip >> 16 & 255)
                <<"." << (clientip >> 8 & 255) << "." << (clientip & 255) << ":" << clientport;

                return ss.str();
            };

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
                    
                    auto newclient = new kvdblite::client();
                    newclient->addr = client_addr;
                    newclient->fd = connfd;
                    um.insert(&newclient->fd);
                    
                    struct epoll_event newev;
                    newev.data.fd = connfd;
                    newev.events = EPOLLIN | EPOLLOUT | EPOLLET;
                    if(epoll_ctl(epollfd, EPOLL_CTL_ADD, connfd, &newev) == -1)
                    {
                        msg("error registering client event.");
                        close(connfd);
                    }

                    processed.push_back(connfd);
                }
            }
            else
            {
                int clientfd = efd;
                kvdblite::client *c = container_of(kvdblite::client,fd,um.lookup(&clientfd));

                if(c->expired < ts_now)
                {
                    c->dispatch_response(COMMAND::CONN_TIMED_OUT);
                    c->flush();

                    int ret = 0;
                    while((ret=c->write_until_eagain(ret)) < c->outoffset)
                    {
                        if(ret == -1)
                        {
                            std::cout << "error during write_until_eagain.\n";
                            break;
                        }
                    }
                    std::string client_addr_str = print_addr(c->addr);
                    std::cout << "Client " << client_addr_str << " timed out.\n";
                    delete_client(clientfd);
                    continue;
                }

                auto serve_client = [&print_addr,c,ev,clientfd]() -> int
                {
                    if(ev.events & EPOLLIN)
                    {
                        int ret = c->read_until_eagain();
                        
                        if(ret == 0 || ret == -1)
                        {
                            if(ret == -1) std::cout << "Error on read." << "\n";
                            std::string client_addr_str = print_addr(c->addr);
                            std::cout << "Client " << client_addr_str << " closed.\n";

                            return -clientfd;
                        }
                        
                        process_remaining_reqs(c);
                    }

                    if((ev.events & EPOLLOUT) && c->want_write)
                    {
                        c->flush();

                        int ret = 0;
                        while((ret=c->write_until_eagain(ret)) < c->outoffset)
                        {
                            if(ret == -1)
                            {
                                std::cout << "error during write_until_eagain.\n";
                                break;
                            }
                        }
                        std::cout << "Finished responding.\n";

                        if(ret != -1) 
                        c->reset();
                        else
                        return -clientfd;
                    }

                    return clientfd;
                };

                pending_tasks.push_back(task_queue.submit(serve_client));
            }
        }

        for(auto &task: pending_tasks)
        {
            task.wait();
            int clientfd = task.get();

            if(clientfd < 0)
            delete_client(-clientfd);
            else
            processed.push_back(clientfd);
        }
        pending_tasks.clear();

        {
        using namespace std::literals::chrono_literals;
        auto now = std::chrono::steady_clock::now();
        if(!processed.empty())
        {
            for(int fd: processed) 
            {
                auto c = container_of(kvdblite::client,fd,um.lookup(&fd));
                c->expired = now + CONN_TIMEOUT;
            }
            timekeeper.register_epoch(now + CONN_TIMEOUT);
            processed.clear();
        }
        }
    }

    return 0;
}