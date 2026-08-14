#include <string>
#include <string_view>
#include <iostream>
#include <vector>
#include <sstream>
#include <cstring>
#include <unordered_map>
#include <csignal>
#include <utility>

#include "common.hpp"
#include "hash_table.hpp"
#include "zset.hpp"
#include "ttl.hpp"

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
    my_timestamp expired;

    client_data(): inbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG,-1)), outbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG,-1)), 
    inoffset(0), outoffset(HEADER_SIZ), nprocessed(0), want_write(false), expired(my_timestamp{}) {}

    client_data(my_timestamp exp): inbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG,-1)), outbuf(std::vector<char>(HEADER_SIZ+K_MAX_MSG,-1)), 
    inoffset(0), outoffset(HEADER_SIZ), nprocessed(0), want_write(false), expired(exp) {}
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

enum class TYPE_INFO: int
{
    STRING,
    ZSET
};

my_timestamp global_now; 
timer<Entry_ttl_counter> entry_expiration_watchdog{};

#define DEFAULT_ENTRY_DUR 3600s
template<class K>
struct alignas(cache_line_size) Entry
{
    K key;
    union
    {
        std::string sv;
        zset<std::string> zv;
    };
    timer_node_t timer_node;
    TYPE_INFO ti;

    Entry() = delete;
    Entry(K &&key, TYPE_INFO ti): key(std::move(key)), ti(ti)
    {
        using namespace std::literals::chrono_literals;
        entry_expiration_watchdog.register_epoch(global_now + DEFAULT_ENTRY_DUR, &timer_node);
    }
    Entry(K &&key, std::string &&value): key(std::move(key)), sv(std::move(value)), ti(TYPE_INFO::STRING)
    {
        using namespace std::literals::chrono_literals;
        entry_expiration_watchdog.register_epoch(global_now + DEFAULT_ENTRY_DUR, &timer_node);
    }
    Entry(K &&key, zset<std::string> &&value): key(std::move(key)), zv(std::move(value)), ti(TYPE_INFO::ZSET)
    {
        using namespace std::literals::chrono_literals;
        entry_expiration_watchdog.register_epoch(global_now + DEFAULT_ENTRY_DUR, &timer_node);
    }

    void renew_expiration()
    {
        entry_expiration_watchdog.remove(&timer_node);

        using namespace std::literals::chrono_literals;
        entry_expiration_watchdog.register_epoch(global_now + DEFAULT_ENTRY_DUR, &timer_node);
    }

    ~Entry()
    {
        switch(ti)
        {
            case TYPE_INFO::STRING:
            sv.~basic_string();
            break;

            case TYPE_INFO::ZSET:
            zv.~zset();
            break;

            default:
            std::unreachable();
            break;
        }

        entry_expiration_watchdog.remove(&timer_node);
    }
};

using entry = Entry<std::string>;

std::unordered_map<std::string, hopscotch_map<std::string>*> glob_table;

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

std::string_view constexpr REQ_UNKNOWN("Request Invalid.");
std::string_view constexpr TABLE_EXIST("Table already exist.");
std::string_view constexpr TABLE_NOT_EXIST("Table does not exist.");
std::string_view constexpr TABLE_CREATED("Table created.");
std::string_view constexpr KEY_NOT_EXIST("Key does not exist.");
std::string_view constexpr RECORD_UPSERTED("Record inserted/updated.");
std::string_view constexpr RECORD_ERASED("Record deleted.");
std::string_view constexpr ERR_MISC("Error during operation.");

std::string_view constexpr ZADD("Zadd success.");
std::string_view constexpr ZLOOKUP_NIL("Znode does not exist.");
std::string_view constexpr ZREM("Zrem success.");
std::string_view constexpr ZQUERY_NONE("[NONE]");
std::string_view constexpr ZSELECT_OOB("Rank is not in the set.");
std::string_view constexpr NOT_A_ZSET("Type mismatch: not a Zset.");
std::string_view constexpr ALREADY_ZSET("Associated value is already a Zset.");

std::string_view constexpr ARG_COUNT_ERROR("Need more arguments for given command.");
std::string_view constexpr CONN_EXPIRED("Connection timed out.");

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

    auto hm = new hopscotch_map<decltype(entry::key)>(1);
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

    auto table = glob_table[table_name];
    auto found = table->lookup(&key);
    if(!found)
    {
        dispatch_respond(cd, KEY_NOT_EXIST);
        return;
    }

    entry *e = container_of(entry,key,found);
    switch(e->ti)
    {
        case TYPE_INFO::STRING:
        dispatch_respond(cd, e->sv);
        break;
        case TYPE_INFO::ZSET:
        {
        std::string res = "[Zset of size " + std::to_string(e->zv.size()) + ']';
        dispatch_respond(cd, res);
        }
        break;
        default:
        std::unreachable();
        break;
    }
    e->renew_expiration();
}

inline void respond_upsert(client_data *const cd, std::string const &table_name, std::string const &key, std::string const &value)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    auto table = glob_table[table_name];
    auto found = table->lookup(&key);
    if(found) 
    {
        entry *e = container_of(entry,key,found);
        switch(e->ti)
        {
            case TYPE_INFO::STRING:
            get_field(entry,key,found,sv) = std::move(value);
            break;
            case TYPE_INFO::ZSET:
            {
                e->zv.~zset();
                new(&e->sv) std::string(std::move(value));
                e->ti = TYPE_INFO::STRING;
            }
            break;
            default:
            std::unreachable();
            break;
        }
        e->renew_expiration();
    }
    else
    {
        entry *newentry = new entry(std::move(*const_cast<std::string*>(&key)), std::move(*const_cast<std::string*>(&value)));
        found = table->insert(&newentry->key);
    }

    if(found)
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

    auto &table = glob_table[table_name];
    auto deleted = table->remove(&key);
    if(deleted)
    {
        dispatch_respond(cd, RECORD_ERASED);
        delete container_of(entry,key,deleted);
    }
    else
    dispatch_respond(cd, KEY_NOT_EXIST);
}

inline void respond_to_zset(client_data *const cd, std::string const &table_name, std::string const &key)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    auto table = glob_table[table_name];
    auto found = table->lookup(&key);
    if(!found)
    {
        entry *newentry = new entry(std::move(*const_cast<std::string*>(&key)), TYPE_INFO::ZSET);
        new(&newentry->zv) zset<std::string>();
        found = table->insert(&newentry->key);
    }
    else
    {
        entry *e = container_of(entry,key,found);
        if(e->ti == TYPE_INFO::ZSET)
        {
            dispatch_respond(cd, ALREADY_ZSET);
            return;
        }
        e->sv.~basic_string();
        new(&e->zv) zset<std::string>();
        e->ti = TYPE_INFO::ZSET;
        e->renew_expiration();
    }

    if(found)
    dispatch_respond(cd, RECORD_UPSERTED);
    else
    dispatch_respond(cd, ERR_MISC);
}

inline void respond_zset_zadd(client_data *const cd, std::string const &table_name, std::string const &key, std::string const &score, std::string const &name)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    auto table = glob_table[table_name];
    auto found = table->lookup(&key);
    
    entry *e = container_of(entry,key,found);
    if(e->ti != TYPE_INFO::ZSET)
    {
        dispatch_respond(cd, NOT_A_ZSET);
        return;
    }
    e->renew_expiration();

    double scr = std::stod(score);
    znode *zn = new znode{.score=scr, .name=std::move(name)};
    auto inserted = e->zv.zadd(zn);

    if(!inserted)
    {
        dispatch_respond(cd, ERR_MISC);
        delete zn;
    }
    else
    dispatch_respond(cd, ZADD);
}

inline void respond_zset_zlookup(client_data *const cd, std::string const &table_name, std::string const &key, std::string const &name)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    auto table = glob_table[table_name];
    auto ptr = table->lookup(&key);

    entry *e = container_of(entry,key,ptr);
    if(e->ti != TYPE_INFO::ZSET)
    {
        dispatch_respond(cd, NOT_A_ZSET);
        return;
    }
    e->renew_expiration();
    
    auto found = e->zv.zlookup(name);
    if(!found)
    dispatch_respond(cd, ZLOOKUP_NIL);
    else
    {
        std::string resp = found->name + " " + std::to_string(found->score);
        dispatch_respond(cd, resp);
    }
}

inline void respond_zset_zrem(client_data *const cd, std::string const &table_name, std::string const &key, std::string const &name)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    auto table = glob_table[table_name];
    auto ptr = table->lookup(&key);

    entry *e = container_of(entry,key,ptr);
    if(e->ti != TYPE_INFO::ZSET)
    {
        dispatch_respond(cd, NOT_A_ZSET);
        return;
    }
    e->renew_expiration();

    auto &zset = e->zv;
    auto exist = zset.zlookup(name);
    if(!exist)
    {
        dispatch_respond(cd, ZLOOKUP_NIL);
        return;
    }
    auto removed = zset.zdel(exist);
    if(!removed)
    dispatch_respond(cd, ERR_MISC);
    else
    {
        dispatch_respond(cd, ZREM);
        delete removed;
    }
}

inline void respond_zset_zquery
(
    client_data *const cd, 
    std::string const &table_name,
    std::string const &key, 
    std::string const &score, 
    std::string const &name, 
    std::string const &offset, 
    std::string const &limit
)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    int off = std::stoi(offset);
    int lim = std::stoi(limit);
    double scr = std::stod(score);

    auto table = glob_table[table_name];
    auto ptr = table->lookup(&key);

    entry *e = container_of(entry,key,ptr);
    if(e->ti != TYPE_INFO::ZSET)
    {
        dispatch_respond(cd, NOT_A_ZSET);
        return;
    }
    e->renew_expiration();
    
    auto &zset = e->zv;
    znode prox{.score=scr, .name=std::move(name)};
    auto result = zset.zquery(&prox,off,lim);

    if(result.empty())
    {
        dispatch_respond(cd, ZQUERY_NONE);
        return;
    }

    std::string resp;
    resp.reserve(1024);
    for(auto zn: result)
    {
        resp += zn->name + " " + std::to_string(zn->score) + ",";
    }
    dispatch_respond(cd, resp);
}

inline void respond_zset_zrank(client_data *const cd, std::string const &table_name, std::string const &key, std::string const &name)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    auto table = glob_table[table_name];
    auto ptr = table->lookup(&key);

    entry *e = container_of(entry,key,ptr);
    if(e->ti != TYPE_INFO::ZSET)
    {
        dispatch_respond(cd, NOT_A_ZSET);
        return;
    }
    e->renew_expiration();

    auto &zset = e->zv;
    auto found = zset.zlookup(name);
    if(!found)
    {
        dispatch_respond(cd, ZLOOKUP_NIL);
        return;
    }

    int rank = zset.zrank(found);
    if(rank == -1)
    dispatch_respond(cd, ERR_MISC);
    else
    dispatch_respond(cd, std::to_string(rank));
}

inline void respond_zset_zselect(client_data *const cd, std::string const &table_name, std::string const &key, std::string const &rank)
{
    if(!is_table_exist(table_name))
    {
        dispatch_respond(cd, TABLE_NOT_EXIST);
        return;
    }

    auto table = glob_table[table_name];
    auto ptr = table->lookup(&key);

    entry *e = container_of(entry,key,ptr);
    if(e->ti != TYPE_INFO::ZSET)
    {
        dispatch_respond(cd, NOT_A_ZSET);
        return;
    }
    e->renew_expiration();

    auto &zset = e->zv;
    int rnk = std::stoi(rank);
    auto found = zset.zselect(rnk);

    if(!found)
    {
        dispatch_respond(cd, ZSELECT_OOB);
        return;
    }
    else
    {
        std::string resp = found->name + " " + std::to_string(found->score);
        dispatch_respond(cd, resp);
    }
}

inline void respond_connection_expired(client_data *const cd)
{
    dispatch_respond(cd, CONN_EXPIRED);
    cd->nprocessed++;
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
    
    std::vector<std::string> v;
    v.reserve(7);
    for(auto const &req: reqs)
    {
        std::stringstream ss(req);

        int argc = -1;
        std::string stmp;
        while((argc < 7) && (ss >> stmp))
        {
            v.push_back({});
            stmp.swap(v.back());
            ++argc;
        }

        auto comm = get_command(std::stoul(v[0]));

        switch(comm)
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
    
            default: dispatch_respond(cd, REQ_UNKNOWN); goto DONE; break;
        }

        switch(comm)
        {
            case COMMAND::CREATE: respond_create_table(cd, v[1]); break;
            case COMMAND::READ: respond_read(cd, v[1], v[2]); break;
            case COMMAND::UPSERT: respond_upsert(cd, v[1], v[2], v[3]); break;
            case COMMAND::DELETE: respond_delete(cd, v[1], v[2]); break;
            
            case COMMAND::TO_ZSET: respond_to_zset(cd, v[1], v[2]); break;
            case COMMAND::ZADD: respond_zset_zadd(cd, v[1], v[2], v[3], v[4]); break;
            case COMMAND::ZLOOKUP: respond_zset_zlookup(cd, v[1], v[2], v[3]); break;
            case COMMAND::ZREM: respond_zset_zrem(cd, v[1], v[2], v[3]); break;
            case COMMAND::ZQUERY: respond_zset_zquery(cd, v[1], v[2], v[3], v[4], v[5], v[6]); break;
            case COMMAND::ZRANK: respond_zset_zrank(cd, v[1], v[2], v[3]); break;
            case COMMAND::ZSELECT: respond_zset_zselect(cd, v[1], v[2], v[3]); break;

            default: std::unreachable(); break;
        }

        if(false)
        {
            ARG_COUNT_ERR:
            dispatch_respond(cd, ARG_COUNT_ERROR);
        }

        DONE:
        cd->nprocessed += 1;
        v.clear();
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
    
    timer timekeeper = timer();
    hopscotch_map<int> um(1);
    std::vector<int> processed;
    processed.reserve(MAX_EVENTS);

    while(true)
    {
        auto get_duration = [](my_timestamp const &now, my_timestamp const &future) __attribute__((always_inline)) -> int
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::duration<double,std::milli>(future-now))
            .count();
        };

        auto purge_entries = [](timer_node_t *tn) __attribute__((always_inline))
        {
            while(tn)
            {
                auto next = tn->next;
                entry *e = container_of(entry,timer_node,tn);
                auto table = glob_table["NEWTABLE"];
                table->remove(&e->key);
                delete e;
                tn = next;
            }
        };

        global_now = std::chrono::steady_clock::now();
        int epolltimeout = -1;
        my_timestamp next_deadline {};
        if(!timekeeper.empty())
        {
            next_deadline = timekeeper.next_deadline();
            epolltimeout = std::max(get_duration(global_now, next_deadline), epolltimeout);
        }

        // Blocking
        int neventsready = epoll_wait(epollfd, evs.data(), MAX_EVENTS, epolltimeout);
        // Blocking

        global_now = std::chrono::steady_clock::now();
        if(next_deadline != my_timestamp{} && global_now >= next_deadline) timekeeper.advance();
        while(!entry_expiration_watchdog.empty() && global_now >= entry_expiration_watchdog.next_deadline()) 
        {
            auto delete_list = entry_expiration_watchdog.advance(true);
            purge_entries(delete_list);
        }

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
                    
                    auto newcd = new client_data();
                    newcd->addr = client_addr;
                    newcd->fd = connfd;
                    um.insert(&newcd->fd);
                    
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
                auto delete_client = [&um,&epollfd](int clientfd)__attribute__((always_inline))
                {
                    auto k = um.remove(&clientfd);
                    delete container_of(client_data,fd,k);
                    epoll_ctl(epollfd, EPOLL_CTL_DEL, clientfd, nullptr);
                    close(clientfd);
                };
                int clientfd = efd;
                client_data *cd = container_of(client_data,fd,um.lookup(&clientfd));

                if(cd->expired < global_now)
                {
                    respond_connection_expired(cd);
                    respond_to_client(cd);

                    int ret = -1;
                    while((ret=write_until_eagain(clientfd, cd->outbuf, cd->outoffset, 0)) < cd->outoffset)
                    {
                        if(ret == -1)
                        {
                            std::cout << "error during write_until_eagain.\n";
                            break;
                        }
                    }
                    std::string client_addr_str = print_addr(cd->addr);
                    std::cout << "Client " << client_addr_str << " timed out.\n";
                    delete_client(clientfd);
                    continue;
                }

                if(ev.events & EPOLLIN)
                {
                    int ret = read_until_eagain(clientfd, cd->inbuf, cd->inoffset);
                    
                    if(ret == 0 || ret == -1)
                    {
                        if(ret == -1) std::cout << "Error on read." << "\n";
                        std::string client_addr_str = print_addr(cd->addr);
                        std::cout << "Client " << client_addr_str << " closed.\n";

                        delete_client(clientfd);
                        continue;
                    }
                    
                    process_remaining_reqs(cd);
                    processed.push_back(clientfd);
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
                            delete_client(clientfd);
                            break;
                        }
                    }
                    std::cout << "Finished responding.\n";

                    if(ret != -1) 
                    {
                        cd->want_write = false;
                        cd->outoffset = HEADER_SIZ;
                        cd->inoffset = 0;
                        cd->nprocessed = 0;
                    }
                    processed.push_back(clientfd);
                }
            }
        }

        {
        using namespace std::literals::chrono_literals;
        auto now = std::chrono::steady_clock::now();
        if(!processed.empty())
        {
            for(int fd: processed) 
            {
                auto cd = container_of(client_data,fd,um.lookup(&fd));
                cd->expired = now + 1500ms;
            }
            timekeeper.register_epoch(now + 1500ms);
            processed.clear();
        }
        }
    }

    return 0;
}