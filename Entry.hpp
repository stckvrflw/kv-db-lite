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

#include <new>
#include <string>
#include <atomic>
#include "zset.hpp"
#include "ttl.hpp"

#define DEFAULT_ENTRY_DUR 3600s

constexpr std::size_t cache_line_size = std::hardware_constructive_interference_size;

extern kvdblite::timer<kvdblite::Entry_ttl_counter> entry_expiration_watchdog;
extern std::int64_t volatile global_now;

extern std::mutex entry_expiration_watchdog_mu;

namespace kvdblite
{

template<class K> 
struct Entry;

using entry = Entry<std::string>;

enum class TYPE_INFO: int
{
    STRING,
    ZSET
};

template<class K>
struct alignas(cache_line_size) Entry
{
    struct alignas(std::hardware_destructive_interference_size) tagged_vptr
    {
        std::atomic<std::uintptr_t> vptr; // must guarantee 16 byte alignment, for packed counter
        TYPE_INFO ti;

        tagged_vptr() = delete;
        tagged_vptr(TYPE_INFO ti) = delete;
        tagged_vptr(void *addr, TYPE_INFO ti): ti(ti)
        {
            std::uintptr_t uaddr = reinterpret_cast<std::uintptr_t>(addr);
            if((uaddr & (16ull-1ull)) != 0)
            {
                std::stringstream ss;
                ss << "tagged_ptr error: ";
                ss << "address " << std::hex << addr << " is not aligned to 16 bytes.";
                throw std::runtime_error(ss.str());
            }

            vptr.store(uaddr);
        }

        inline void acquire() noexcept
        {
            vptr.fetch_add(1);
        }

        inline void release() noexcept
        {
            vptr.fetch_sub(1);
        }

        inline bool is_hazardous() noexcept
        {
            return (vptr.load() & (16ull-1ull)) > 0;
        }

        // don't care about count - ignore data race
        inline void *get() noexcept 
        {
            std::uintptr_t ptr = vptr.load(std::memory_order_relaxed);
            ptr &= (~(16ull-1ull));
            return reinterpret_cast<void*>(ptr);
        }
    };

    K key;
    timer_node_t timer_node;
    std::atomic<bool> flag_delete;
    alignas(std::hardware_destructive_interference_size)
    std::atomic<tagged_vptr*> value;
    alignas(std::hardware_destructive_interference_size)
    std::atomic<int> refcount;

    Entry() = delete;
    Entry(K &&key, TYPE_INFO type_info): key(std::move(key)), refcount(0), flag_delete(false)
    {
        tagged_vptr *tmp = nullptr;
        switch(type_info)
        {
            case TYPE_INFO::STRING:
            {
            void *aligned_16 = std::aligned_alloc(16, sizeof(std::string));
            std::string *str = new(aligned_16) std::string();
            tmp = new tagged_vptr(str, type_info);
            }
            break;
            case TYPE_INFO::ZSET:
            {
            void *aligned_16 = std::aligned_alloc(16, sizeof(zset<std::string>));
            zset<std::string> *zs = new(aligned_16) zset<std::string>();
            tmp = new tagged_vptr(zs, type_info);
            }
            break;
            default:
            std::unreachable();
            break;
        }
        value.store(tmp);

        using tp = std::chrono::steady_clock::time_point;
        tp current_now(std::chrono::duration_cast<tp::duration>(std::chrono::milliseconds(global_now)));

        std::lock_guard<std::mutex> lg(entry_expiration_watchdog_mu);
        using namespace std::literals::chrono_literals;
        entry_expiration_watchdog.register_epoch(current_now + DEFAULT_ENTRY_DUR, &timer_node);
    }
    Entry(K &&key, std::string &&svalue): key(std::move(key)), refcount(0), flag_delete(false)
    {
        void *aligned_16 = std::aligned_alloc(16, sizeof(std::string));
        std::string *str = new(aligned_16) std::string(std::move(svalue));
        tagged_vptr *tmp = new tagged_vptr(str, TYPE_INFO::STRING);
        value.store(tmp);

        using tp = std::chrono::steady_clock::time_point;
        tp current_now(std::chrono::duration_cast<tp::duration>(std::chrono::milliseconds(global_now)));

        std::lock_guard<std::mutex> lg(entry_expiration_watchdog_mu);
        using namespace std::literals::chrono_literals; 
        entry_expiration_watchdog.register_epoch(current_now + DEFAULT_ENTRY_DUR, &timer_node);
    }
    ~Entry()
    {
        tagged_vptr *tmp = value.load();
        if(!tmp) return;

        while(tmp->is_hazardous());
        void *ptr = tmp->get();
        std::free(ptr);
        delete tmp;
    }

    void renew_expiration() noexcept(
        noexcept(entry_expiration_watchdog.remove(std::declval<timer_node_t*>())) &&
        noexcept(entry_expiration_watchdog.register_epoch(std::declval<my_timestamp>()))
    )
    {
        std::lock_guard<std::mutex> lg(entry_expiration_watchdog_mu);

        entry_expiration_watchdog.remove(&timer_node);

        using tp = std::chrono::steady_clock::time_point;
        tp current_now(std::chrono::duration_cast<tp::duration>(std::chrono::milliseconds(global_now)));
        
        using namespace std::literals::chrono_literals;
        entry_expiration_watchdog.register_epoch(current_now + DEFAULT_ENTRY_DUR, &timer_node);
    }

    void detach_from_expiration_watchdog()
    {
        std::lock_guard<std::mutex> lg(entry_expiration_watchdog_mu);
        entry_expiration_watchdog.remove(&timer_node);
    }

    void acquire() noexcept
    {refcount.fetch_add(1);}

    void release() noexcept
    {refcount.fetch_sub(1);}

    int get_refcount() const noexcept
    {return refcount.load();}

    bool is_hazardous() const noexcept
    {return refcount.load() != 0;}

    void mark_for_deletion() noexcept
    {flag_delete.store(true);}

    bool marked_for_deletion() const noexcept
    {return flag_delete.load();}
};

}