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
#include "zset.hpp"
#include "ttl.hpp"

#define DEFAULT_ENTRY_DUR 3600s

constexpr std::size_t cache_line_size = std::hardware_constructive_interference_size;

extern kvdblite::timer<kvdblite::Entry_ttl_counter> entry_expiration_watchdog;
extern kvdblite::my_timestamp global_now;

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
    K key;
    union
    {
        std::string sv;
        zset<std::string> zv;
    };
    timer_node_t timer_node;
    TYPE_INFO ti;

    Entry() = delete;
    Entry(K &&key, TYPE_INFO ti) noexcept(
        std::is_nothrow_move_constructible_v<K> &&
        noexcept(entry_expiration_watchdog.register_epoch(std::declval<my_timestamp>()))
    )
    : key(std::move(key)), ti(ti)
    {
        using namespace std::literals::chrono_literals;
        entry_expiration_watchdog.register_epoch(global_now + DEFAULT_ENTRY_DUR, &timer_node);
    }
    Entry(K &&key, std::string &&value) noexcept(
        std::is_nothrow_move_constructible_v<K> &&
        std::is_nothrow_move_constructible_v<decltype(sv)> &&
        noexcept(entry_expiration_watchdog.register_epoch(std::declval<my_timestamp>()))
    )
    : key(std::move(key)), sv(std::move(value)), ti(TYPE_INFO::STRING)
    {
        using namespace std::literals::chrono_literals;
        entry_expiration_watchdog.register_epoch(global_now + DEFAULT_ENTRY_DUR, &timer_node);
    }
    Entry(K &&key, zset<std::string> &&value) noexcept(
        std::is_nothrow_move_constructible_v<K> &&
        std::is_nothrow_move_constructible_v<decltype(zv)> &&
        noexcept(entry_expiration_watchdog.register_epoch(std::declval<my_timestamp>()))
    )
    : key(std::move(key)), zv(std::move(value)), ti(TYPE_INFO::ZSET)
    {
        using namespace std::literals::chrono_literals;
        entry_expiration_watchdog.register_epoch(global_now + DEFAULT_ENTRY_DUR, &timer_node);
    }

    void renew_expiration() noexcept(
        noexcept(entry_expiration_watchdog.remove(std::declval<timer_node_t*>())) &&
        noexcept(entry_expiration_watchdog.register_epoch(std::declval<my_timestamp>()))
    )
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

}