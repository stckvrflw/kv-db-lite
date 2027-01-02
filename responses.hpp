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

#include <string_view>

#include "hash_table.hpp"
#include "Entry.hpp"
#include "mempool.hpp"
#include "threadpool.hpp"

extern kvdblite::hopscotch_map<kvdblite::entry*,kvdblite::owning,char> entry_table_assoc;
extern kvdblite::mempool<kvdblite::entry> entry_pool;

extern std::shared_mutex entry_table_assoc_mu;
extern std::mutex entry_pool_mu;
// extern std::mutex entry_expiration_watchdog_mu;

extern kvdblite::threadpool task_queue;

namespace kvdblite
{

std::string_view constexpr REQ_UNKNOWN("Request Invalid.");
std::string_view constexpr TABLE_NOT_EXIST("Table does not exist.");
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

struct alignas(std::hardware_constructive_interference_size) glob_table_value_type
{
    std::shared_mutex table_mu;
    hopscotch_map<std::string, non_owning> table;

    glob_table_value_type(): table(1) {}
};

class responses
{
    private:
    std::string zset_zquery_buf;
    std::vector<char> &buf;
    std::size_t &offset;
    
    using table_type = glob_table_value_type;
    using table_ret_type = typename decltype(glob_table_value_type::table)::Ret;

    inline void write(std::string_view resp)
    {
        auto it = buf.begin() + offset;
        *reinterpret_cast<int*>(&(*it)) = resp.length();
        std::copy(resp.begin(), resp.end(), it + HEADER_SIZ);
        
        offset += HEADER_SIZ + resp.length();
    }

    inline void guarded_entry_renew_expiration(entry *e)
    {
        // std::lock_guard<std::mutex> lg(entry_expiration_watchdog_mu);
        e->renew_expiration();
    }

    inline table_ret_type guarded_table_lookup(table_type *gtv, std::string const &key)
    {
        std::shared_lock<std::shared_mutex> lg(gtv->table_mu);
        return gtv->table.lookup(&key);
    }

    inline table_ret_type guarded_table_insert(table_type *gtv, std::string *key)
    {
        std::unique_lock<std::shared_mutex> lg(gtv->table_mu);
        return gtv->table.insert(key);
    }

    inline table_ret_type guarded_table_remove(table_type *gtv, std::string *key)
    {
        std::unique_lock<std::shared_mutex> lg(gtv->table_mu);
        return gtv->table.remove(key);
    }

    inline decltype(entry_table_assoc)::RetInsert guarded_entry_assoc_insert(std::pair<entry*,char> &&kv)
    {
        std::unique_lock<std::shared_mutex> lg(entry_table_assoc_mu);
        return entry_table_assoc.insert(std::move(kv));
    }

    inline decltype(entry_table_assoc)::Ret guarded_entry_assoc_remove(entry *e)
    {
        std::unique_lock<std::shared_mutex> lg(entry_table_assoc_mu);
        return entry_table_assoc.remove(e);
    }

    inline entry* guarded_entry_pool_construct(auto &&key, auto &&value)
    {
        std::lock_guard<std::mutex> lg(entry_pool_mu);
        return entry_pool.construct(std::move(key), std::move(value));
    }

    inline void guarded_entry_pool_destroy(entry *e)
    {
        std::lock_guard<std::mutex> lg(entry_pool_mu);
        entry_pool.destroy(e);
    }

    public:
    responses(std::vector<char> &buf, std::size_t &offset) noexcept: buf(buf), offset(offset) 
    {zset_zquery_buf.reserve(K_MAX_MSG);}

    inline void respond_create_table(table_type *gtv) 
    {
        write("DISABLED");
    }

    inline void respond_table_not_exist() 
    {
        write(TABLE_NOT_EXIST);
    }

    inline void respond_unknown_request() 
    {
        write(REQ_UNKNOWN);
    }

    inline void respond_arg_count_error() 
    {
        write(ARG_COUNT_ERROR);
    }

    inline void respond_read(table_type *gtv, std::string const &key)
    {
        table_ret_type found = guarded_table_lookup(gtv, key);
        if(!found)
        {
            write(KEY_NOT_EXIST);
            return;
        }

        entry *e = container_of(entry,key,found);
        e->acquire();
        if(e->marked_for_deletion())
        {
            e->release();
            write(KEY_NOT_EXIST);
            return;
        }
        entry::tagged_vptr *vptr = e->value.load();
        vptr->acquire();
        switch(vptr->ti)
        {
            case TYPE_INFO::STRING:
            write(*reinterpret_cast<std::string*>(vptr->get()));
            break;
            case TYPE_INFO::ZSET:
            {
            std::string res = "[Zset of size " + std::to_string(reinterpret_cast<zset<std::string>*>(vptr->get())->size()) + ']';
            write(res);
            }
            break;
            default:
            std::unreachable();
            break;
        }
        vptr->release();

        guarded_entry_renew_expiration(e);
        e->release();
    }

    inline void respond_upsert(table_type *gtv, int table_no, std::string const &key, std::string const &value)
    {
        table_ret_type found = guarded_table_lookup(gtv, key);
        if(found) 
        {
            entry *e = container_of(entry,key,found);
            e->acquire();
            if(e->marked_for_deletion())
            {
                e->release();
                goto REINSERT;
            }
            
            void *aligned_16 = std::aligned_alloc(16, sizeof(std::string));
            std::string *str = new(aligned_16) std::string(std::move(value));
            entry::tagged_vptr *new_vptr = new entry::tagged_vptr(str, TYPE_INFO::STRING);
            entry::tagged_vptr *old_vptr = e->value.exchange(new_vptr);

            guarded_entry_renew_expiration(e);
            e->release();

            // deferred reclamation
            auto reclaim_vptr = [old_vptr]()
            {
                if(!old_vptr) return;

                while(old_vptr->is_hazardous());
                std::free(old_vptr->get());
                delete old_vptr;
            };
            task_queue.submit(reclaim_vptr);
        }
        else
        {
REINSERT:
            entry *newentry = guarded_entry_pool_construct(std::move(const_cast<std::string&>(key)), std::move(const_cast<std::string&>(value)));
            found = guarded_table_insert(gtv, &newentry->key);
            assert(guarded_entry_assoc_insert({newentry, table_no}));
        }

        if(found)
        write(RECORD_UPSERTED);
        else
        write(ERR_MISC);
    }

    inline void respond_delete(table_type *gtv, std::string const &key)
    {
        auto deleted = guarded_table_remove(gtv, const_cast<std::string*>(&key));
        if(deleted)
        {
            entry *e = container_of(entry,key,deleted);
            e->mark_for_deletion();

            guarded_entry_assoc_remove(e);
            
            // deferred reclamation
            auto reclaim_entry = [e,this]()
            {
                while(e->is_hazardous());
                e->detach_from_expiration_watchdog();
                guarded_entry_pool_destroy(e);
            };
            task_queue.submit(reclaim_entry);

            write(RECORD_ERASED);
        }
        else
        write(KEY_NOT_EXIST);
    }

    inline void respond_to_zset(table_type *gtv, int table_no, std::string const &key)
    {
        table_ret_type found = guarded_table_lookup(gtv, key);
        if(!found)
        {
REINSERT:
            entry *newentry = guarded_entry_pool_construct(std::move(*const_cast<std::string*>(&key)), TYPE_INFO::ZSET);
            found = guarded_table_insert(gtv, &newentry->key);
            assert(guarded_entry_assoc_insert({newentry, table_no}));
        }
        else
        {
            entry *e = container_of(entry,key,found);
            e->acquire();
            if(e->marked_for_deletion())
            {
                e->release();
                goto REINSERT;
            }
            entry::tagged_vptr *old_vptr = e->value.load();
            old_vptr->acquire();
            if(old_vptr->ti == TYPE_INFO::ZSET)
            {
                old_vptr->release();
                e->release();
                write(ALREADY_ZSET);
                return;
            }

            old_vptr->release();
            void *aligned_16 = std::aligned_alloc(16, sizeof(zset<std::string>));
            zset<std::string> *zs = new(aligned_16) zset<std::string>();
            entry::tagged_vptr *new_vptr = new entry::tagged_vptr(zs, TYPE_INFO::ZSET);
            old_vptr = e->value.exchange(new_vptr);

            guarded_entry_renew_expiration(e);
            e->release();

            // deferred reclamation
            auto reclaim_vptr = [old_vptr]()
            {
                if(!old_vptr) return;

                while(old_vptr->is_hazardous());
                std::free(old_vptr->get());
                delete old_vptr;
            };
            task_queue.submit(reclaim_vptr);
        }

        if(found)
        write(RECORD_UPSERTED);
        else
        write(ERR_MISC);
    }

    inline void respond_zset_zadd(table_type *gtv, std::string const &key, std::string const &score, std::string const &name)
    {
        table_ret_type found = guarded_table_lookup(gtv, key);
        if(!found)
        {
            write(KEY_NOT_EXIST);
            return;
        }
        
        entry *e = container_of(entry,key,found);
        e->acquire();
        if(e->marked_for_deletion())
        {
            e->release();
            write(KEY_NOT_EXIST);
            return;
        }
        entry::tagged_vptr *vptr = e->value.load();
        vptr->acquire();
        if(vptr->ti != TYPE_INFO::ZSET)
        {
            vptr->release();
            e->release();
            write(NOT_A_ZSET);
            return;
        }
        guarded_entry_renew_expiration(e);

        double scr = std::stod(score);
        bool inserted;
        zset<std::string> *zv = reinterpret_cast<zset<std::string>*>(vptr->get());

        { // Critical Section
        auto write_lock = zv->acquire_write_lock();
        inserted = zv->zadd(scr, std::move(const_cast<std::string&>(name)));
        }

        vptr->release();
        e->release();

        if(!inserted) [[unlikely]]
        write(ERR_MISC);
        else
        write(ZADD);
    }

    inline void respond_zset_zlookup(table_type *gtv, std::string const &key, std::string const &name)
    {
        table_ret_type ptr = guarded_table_lookup(gtv, key);
        if(!ptr)
        {
            write(KEY_NOT_EXIST);
            return;
        }

        entry *e = container_of(entry,key,ptr);
        e->acquire();
        if(e->marked_for_deletion())
        {
            e->release();
            write(KEY_NOT_EXIST);
            return;
        }
        entry::tagged_vptr *vptr = e->value.load();
        vptr->acquire();
        if(vptr->ti != TYPE_INFO::ZSET)
        {
            vptr->release();
            e->release();
            write(NOT_A_ZSET);
            return;
        }
        guarded_entry_renew_expiration(e);
        
        znode *found;
        zset<std::string> *zv = reinterpret_cast<zset<std::string>*>(vptr->get());

        { // Critical Section
        auto read_lock = zv->acquire_read_lock();
        found = zv->zlookup(name);
        }
        
        if(!found)
        {
            vptr->release();
            e->release();
            write(ZLOOKUP_NIL);
        }
        else
        {
            std::string resp = found->name + " " + std::to_string(found->score);
            vptr->release();
            e->release();
            write(resp);
        }
    }

    inline void respond_zset_zrem(table_type *gtv, std::string const &key, std::string const &name)
    {
        table_ret_type ptr = guarded_table_lookup(gtv, key);
        if(!ptr)
        {
            write(KEY_NOT_EXIST);
            return;
        }

        entry *e = container_of(entry,key,ptr);
        e->acquire();
        if(e->marked_for_deletion())
        {
            e->release();
            write(KEY_NOT_EXIST);
            return;
        }
        entry::tagged_vptr *vptr = e->value.load();
        vptr->acquire();
        if(vptr->ti != TYPE_INFO::ZSET)
        {
            vptr->release();
            e->release();
            write(NOT_A_ZSET);
            return;
        }
        guarded_entry_renew_expiration(e);

        zset<std::string> *zv = reinterpret_cast<zset<std::string>*>(vptr->get());
        
        znode *exist;

        { // Critical Section
        auto read_lock = zv->acquire_read_lock();
        exist = zv->zlookup(name);
        }

        if(!exist)
        {
            vptr->release();
            e->release();
            write(ZLOOKUP_NIL);
            return;
        }

        znode *removed;

        { // Critical Section
        auto write_lock = zv->acquire_write_lock();
        removed = zv->zdel(exist);
        }

        vptr->release();
        e->release();

        if(!removed)
        write(ERR_MISC);
        else
        write(ZREM);
    }

    inline void respond_zset_zquery
    (
        table_type *gtv,
        std::string const &key, 
        std::string const &score, 
        std::string const &name, 
        std::string const &offset, 
        std::string const &limit
    )
    {
        auto ptr = guarded_table_lookup(gtv, key);
        if(!ptr)
        {
            write(KEY_NOT_EXIST);
            return;
        }

        int off = std::stoi(offset);
        int lim = std::stoi(limit);
        double scr = std::stod(score);

        entry *e = container_of(entry,key,ptr);
        e->acquire();
        if(e->marked_for_deletion())
        {
            e->release();
            write(KEY_NOT_EXIST);
            return;
        }
        entry::tagged_vptr *vptr = e->value.load();
        vptr->acquire();
        if(vptr->ti != TYPE_INFO::ZSET)
        {
            vptr->release();
            e->release();
            write(NOT_A_ZSET);
            return;
        }
        guarded_entry_renew_expiration(e);
        
        zset<std::string> *zv = reinterpret_cast<zset<std::string>*>(vptr->get());
        znode prox{.score=scr, .name=std::move(name)};
        std::vector<znode*> result;
        zset_zquery_buf.clear();

        { // Critical Section
        auto read_lock = zv->acquire_read_lock();
        result = zv->zquery(&prox,off,lim);

        for(auto zn: result)
        {
            zset_zquery_buf += zn->name + " " + std::to_string(zn->score) + ",";
        }
        }

        vptr->release();
        e->release();

        if(result.empty())
        write(ZQUERY_NONE);
        else [[likely]]
        write(zset_zquery_buf);
    }

    inline void respond_zset_zrank(table_type *gtv, std::string const &key, std::string const &name)
    {
        auto ptr = guarded_table_lookup(gtv, key);
        if(!ptr)
        {
            write(KEY_NOT_EXIST);
            return;
        }

        entry *e = container_of(entry,key,ptr);
        e->acquire();
        if(e->marked_for_deletion())
        {
            e->release();
            write(KEY_NOT_EXIST);
            return;
        }
        entry::tagged_vptr *vptr = e->value.load();
        vptr->acquire();
        if(vptr->ti != TYPE_INFO::ZSET)
        {
            vptr->release();
            e->release();
            write(NOT_A_ZSET);
            return;
        }
        guarded_entry_renew_expiration(e);

        zset<std::string> *zv = reinterpret_cast<zset<std::string>*>(vptr->get());

        int rank;
        znode *found;

        { // Critical Section
        auto read_lock = zv->acquire_read_lock();
        found = zv->zlookup(name);
        if(found)
        rank = zv->zrank(found);
        }

        vptr->release();
        e->release();
        
        if(!found)
        write(ZLOOKUP_NIL);
        else [[likely]]
        write(std::to_string(rank));
    }

    inline void respond_zset_zselect(table_type *gtv, std::string const &key, std::string const &rank)
    {
        auto ptr = guarded_table_lookup(gtv, key);
        if(!ptr)
        {
            write(KEY_NOT_EXIST);
            return;
        }

        entry *e = container_of(entry,key,ptr);
        e->acquire();
        if(e->marked_for_deletion())
        {
            e->release();
            write(KEY_NOT_EXIST);
            return;
        }
        entry::tagged_vptr *vptr = e->value.load();
        vptr->acquire();
        if(vptr->ti != TYPE_INFO::ZSET)
        {
            vptr->release();
            e->release();
            write(NOT_A_ZSET);
            return;
        }
        guarded_entry_renew_expiration(e);

        zset<std::string> *zv = reinterpret_cast<zset<std::string>*>(vptr->get());
        int rnk = std::stoi(rank);

        znode *found;
        std::string resp;

        { // Critical Section
        auto read_lock = zv->acquire_read_lock();
        found = zv->zselect(rnk);

        if(found)
        resp = found->name + " " + std::to_string(found->score);
        }

        vptr->release();
        e->release();

        if(!found)
        write(ZSELECT_OOB);
        else
        write(resp);
    }

    inline void respond_connection_expired()
    {
        write(CONN_EXPIRED);
    }
};

}