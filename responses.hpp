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

extern kvdblite::hopscotch_map<kvdblite::entry*,kvdblite::owning,char> entry_table_assoc;
extern kvdblite::mempool<kvdblite::entry> entry_pool;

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

using table_type = hopscotch_map<std::string,non_owning>;

class responses
{
    private:
    std::vector<char> &buf;
    std::size_t &offset;

    inline void write(std::string_view resp)
    {
        auto it = buf.begin() + offset;
        *reinterpret_cast<int*>(&(*it)) = resp.length();
        std::copy(resp.begin(), resp.end(), it + HEADER_SIZ);
        
        offset += HEADER_SIZ + resp.length();
    }

    public:
    responses(std::vector<char> &buf, std::size_t &offset) noexcept: buf(buf), offset(offset) {}

    inline void respond_create_table(table_type *table) 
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

    inline void respond_read(table_type *table, std::string const &key)
    {
        auto found = table->lookup(&key);
        if(!found)
        {
            write(KEY_NOT_EXIST);
            return;
        }

        entry *e = container_of(entry,key,found);
        switch(e->ti)
        {
            case TYPE_INFO::STRING:
            write(e->sv);
            break;
            case TYPE_INFO::ZSET:
            {
            std::string res = "[Zset of size " + std::to_string(e->zv.size()) + ']';
            write(res);
            }
            break;
            default:
            std::unreachable();
            break;
        }
        e->renew_expiration();
    }

    inline void respond_upsert(table_type *table, int table_no, std::string const &key, std::string const &value)
    {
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
            entry *newentry = entry_pool.construct(std::move(const_cast<std::string&>(key)), std::move(const_cast<std::string&>(value)));
            found = table->insert(&newentry->key);
            assert(entry_table_assoc.insert({newentry, table_no}));
        }

        if(found)
        write(RECORD_UPSERTED);
        else
        write(ERR_MISC);
    }

    inline void respond_delete(table_type *table, std::string const &key)
    {
        auto deleted = table->remove(&key);
        if(deleted)
        {
            write(RECORD_ERASED);
            entry *e = container_of(entry,key,deleted);
            entry_pool.destroy(e);
            entry_table_assoc.remove(e);
        }
        else
        write(KEY_NOT_EXIST);
    }

    inline void respond_to_zset(table_type *table, int table_no, std::string const &key)
    {
        auto found = table->lookup(&key);
        if(!found)
        {
            entry *newentry = entry_pool.construct(std::move(*const_cast<std::string*>(&key)), TYPE_INFO::ZSET);
            new(&newentry->zv) zset<std::string>();
            found = table->insert(&newentry->key);
            assert(entry_table_assoc.insert({newentry, table_no}));
        }
        else
        {
            entry *e = container_of(entry,key,found);
            if(e->ti == TYPE_INFO::ZSET)
            {
                write(ALREADY_ZSET);
                return;
            }
            e->sv.~basic_string();
            new(&e->zv) zset<std::string>();
            e->ti = TYPE_INFO::ZSET;
            e->renew_expiration();
        }

        if(found)
        write(RECORD_UPSERTED);
        else
        write(ERR_MISC);
    }

    inline void respond_zset_zadd(table_type *table, std::string const &key, std::string const &score, std::string const &name)
    {
        auto found = table->lookup(&key);
        
        entry *e = container_of(entry,key,found);
        if(e->ti != TYPE_INFO::ZSET)
        {
            write(NOT_A_ZSET);
            return;
        }
        e->renew_expiration();

        double scr = std::stod(score);
        bool inserted = e->zv.zadd(scr, std::move(const_cast<std::string&>(name)));

        if(!inserted) [[unlikely]]
        write(ERR_MISC);
        else
        write(ZADD);
    }

    inline void respond_zset_zlookup(table_type *table, std::string const &key, std::string const &name)
    {
        auto ptr = table->lookup(&key);

        entry *e = container_of(entry,key,ptr);
        if(e->ti != TYPE_INFO::ZSET)
        {
            write(NOT_A_ZSET);
            return;
        }
        e->renew_expiration();
        
        auto found = e->zv.zlookup(name);
        if(!found)
        write(ZLOOKUP_NIL);
        else
        {
            std::string resp = found->name + " " + std::to_string(found->score);
            write(resp);
        }
    }

    inline void respond_zset_zrem(table_type *table, std::string const &key, std::string const &name)
    {
        auto ptr = table->lookup(&key);

        entry *e = container_of(entry,key,ptr);
        if(e->ti != TYPE_INFO::ZSET)
        {
            write(NOT_A_ZSET);
            return;
        }
        e->renew_expiration();

        auto &zset = e->zv;
        auto exist = zset.zlookup(name);
        if(!exist)
        {
            write(ZLOOKUP_NIL);
            return;
        }
        auto removed = zset.zdel(exist);
        if(!removed)
        write(ERR_MISC);
        else
        write(ZREM);
    }

    inline void respond_zset_zquery
    (
        table_type *table,
        std::string const &key, 
        std::string const &score, 
        std::string const &name, 
        std::string const &offset, 
        std::string const &limit
    )
    {
        int off = std::stoi(offset);
        int lim = std::stoi(limit);
        double scr = std::stod(score);

        auto ptr = table->lookup(&key);

        entry *e = container_of(entry,key,ptr);
        if(e->ti != TYPE_INFO::ZSET)
        {
            write(NOT_A_ZSET);
            return;
        }
        e->renew_expiration();
        
        auto &zset = e->zv;
        znode prox{.score=scr, .name=std::move(name)};
        auto result = zset.zquery(&prox,off,lim);

        if(result.empty())
        {
            write(ZQUERY_NONE);
            return;
        }

        std::string resp;
        resp.reserve(1024);
        for(auto zn: result)
        {
            resp += zn->name + " " + std::to_string(zn->score) + ",";
        }
        write(resp);
    }

    inline void respond_zset_zrank(table_type *table, std::string const &key, std::string const &name)
    {
        auto ptr = table->lookup(&key);

        entry *e = container_of(entry,key,ptr);
        if(e->ti != TYPE_INFO::ZSET)
        {
            write(NOT_A_ZSET);
            return;
        }
        e->renew_expiration();

        auto &zset = e->zv;
        auto found = zset.zlookup(name);
        if(!found)
        {
            write(ZLOOKUP_NIL);
            return;
        }

        int rank = zset.zrank(found);
        if(rank == -1)
        write(ERR_MISC);
        else
        write(std::to_string(rank));
    }

    inline void respond_zset_zselect(table_type *table, std::string const &key, std::string const &rank)
    {
        auto ptr = table->lookup(&key);

        entry *e = container_of(entry,key,ptr);
        if(e->ti != TYPE_INFO::ZSET)
        {
            write(NOT_A_ZSET);
            return;
        }
        e->renew_expiration();

        auto &zset = e->zv;
        int rnk = std::stoi(rank);
        auto found = zset.zselect(rnk);

        if(!found)
        {
            write(ZSELECT_OOB);
            return;
        }
        else
        {
            std::string resp = found->name + " " + std::to_string(found->score);
            write(resp);
        }
    }

    inline void respond_connection_expired()
    {
        write(CONN_EXPIRED);
    }
};

}