#pragma once

#include <new>
#include <string>
#include "zset.hpp"
#include "ttl.hpp"

#define DEFAULT_ENTRY_DUR 3600s

constexpr std::size_t cache_line_size = std::hardware_constructive_interference_size;

extern timer<Entry_ttl_counter> entry_expiration_watchdog;
extern my_timestamp global_now;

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