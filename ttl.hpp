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

#include <chrono>
#include <utility>

#include "common.hpp"
#include "priority_queue.hpp"
#include "hash_table.hpp"
#include "mempool.hpp"

namespace kvdblite
{

using my_timestamp = decltype(std::chrono::steady_clock::now());

struct my_timestamp_comp
{
    inline constexpr bool operator()(my_timestamp const *const a, my_timestamp const *const b) const
    {
        return *a > *b;
    }
};

struct my_timestamp_hash
{
    inline constexpr std::size_t operator()(my_timestamp ts) const noexcept
    {
        std::size_t tmp = std::chrono::duration_cast<std::chrono::milliseconds>(ts.time_since_epoch()).count();
        return std::hash<std::size_t>{}(tmp);
    }
};

struct Entry_ttl_counter;

struct timer_node_t
{
    timer_node_t *prev = nullptr;
    timer_node_t *next = nullptr;
    Entry_ttl_counter *container = nullptr;
};

struct Entry_ttl_counter
{
    static constexpr bool propagate_idx = true;
    my_timestamp ts;
    int counter;
    int pq_idx;
    timer_node_t *head; // any nodes still attached here means those nodes are expired, primed for deletion.

    Entry_ttl_counter() noexcept: ts(my_timestamp{}), counter(0), pq_idx(-1), head(nullptr) {}
    Entry_ttl_counter(my_timestamp ts) noexcept: ts(ts), counter(0), pq_idx(-1), head(nullptr) {}

    void push_front(timer_node_t *tn) noexcept
    {
        if(!head)
        {
            head = tn;
        }
        else [[likely]]
        {
            tn->next = head;
            tn->next->prev = tn;
            head = tn;
        }
        tn->container = this;
        ++counter;
    }

    // tn is assumed already part of linked list
    void pop(timer_node_t *tn) noexcept
    {
        if(tn == head) [[unlikely]]
        {
            head = tn->next;
            if(head)
            head->prev = nullptr;
        }
        else
        {
            if(tn->next) tn->next->prev = tn->prev;
            tn->prev->next = tn->next;
        }
        tn->next = tn->prev = nullptr;
        tn->container = nullptr;
        --counter;
    }
};

struct default_my_timestamp_counter
{
    static constexpr bool propagate_idx = false;
    my_timestamp ts;
    int counter;

    default_my_timestamp_counter() noexcept(std::is_nothrow_constructible_v<my_timestamp>): ts(my_timestamp{}), counter(1) {}
    default_my_timestamp_counter(my_timestamp ts) noexcept: ts(ts), counter(1) {}
};

template<class T = void>
class timer
{
    private:
    using Container = std::conditional_t<std::is_void_v<T>, default_my_timestamp_counter, T>;
    priority_queue<my_timestamp*,my_timestamp_comp,Container::propagate_idx,Container> pq;
    hopscotch_map<my_timestamp,non_owning,V_placeholder,my_timestamp_hash> hm;
    mempool<Container> container_pool;

    public:
    timer() noexcept(
        std::is_nothrow_constructible_v<decltype(hm),std::size_t> &&
        std::is_nothrow_constructible_v<decltype(pq)>
    ): hm(1), container_pool(1024) {}

    void register_epoch(my_timestamp const &ts) noexcept(noexcept(pq.push(std::declval<my_timestamp*>())))
    {
        auto found = hm.lookup(&ts);
        if(!found)
        {
            auto newts = container_pool.construct(ts);
            found = hm.insert(&newts->ts);
            auto inserted_idx = pq.push(&newts->ts);
            if constexpr(Container::propagate_idx)
            assert(inserted_idx == newts->pq_idx);
        }
        else
        {
            ++get_field(Container,ts,found,counter);
        }
    }

    Container *register_epoch(my_timestamp const &ts, timer_node_t *tn) noexcept(noexcept(pq.push(std::declval<my_timestamp*>())))
    {
        auto found = hm.lookup(&ts);
        Container *c = nullptr;
        if(!found)
        {
            c = container_pool.construct(ts);
            found = hm.insert(&c->ts);
            auto inserted_idx = pq.push(&c->ts);
            if constexpr(Container::propagate_idx)
            assert(inserted_idx == c->pq_idx);
        }
        else
        {
            c = container_of(Container,ts,found);
        }
        c->push_front(tn);
        return c;
    }

    my_timestamp next_deadline() noexcept
    {
        return get_field(Container,ts,pq.peek(),ts);
    }

    template<class U = T, typename std::enable_if_t<std::is_void_v<U>,int> = 0>
    void advance() noexcept(noexcept(pq.pop()))
    {
        auto tmp = pq.peek(); pq.pop();
        auto deleted = hm.remove(tmp);
        assert(tmp == deleted);
        assert(pq.size() == hm.size());
        container_pool.destroy(container_of(Container,ts,tmp));
    }

    template<class U = T, typename std::enable_if_t<!std::is_void_v<U>,int> = 0>
    timer_node_t *advance() noexcept(noexcept(pq.pop()))
    {
        auto tmp = pq.peek(); pq.pop();
        auto deleted = hm.remove(tmp);
        assert(tmp == deleted);
        assert(pq.size() == hm.size());
        Container *c = container_of(Container,ts,deleted);
        timer_node_t *head = c->head;
        
        container_pool.destroy(c);

        return head;
    }

    void remove(my_timestamp const &ts) noexcept(noexcept(pq.remove_at(std::declval<std::size_t>())))
    {
        auto found = hm.lookup(&ts);
        if(!found) return;

        if(--get_field(Container,ts,found,counter) <= 0)
        {
            auto deleted = hm.remove(&ts);
            pq.remove_at(get_field(Container,ts,deleted,pq_idx));
        }
    }

    void remove(timer_node_t *tn) noexcept(
        noexcept(pq.remove_at(std::declval<std::size_t>())) &&
        noexcept(std::declval<Container*>()->pop(std::declval<timer_node_t*>()))
    )
    {
        Container *c = tn->container;
        c->pop(tn);

        if(c->counter <= 0)
        {
            auto deleted = hm.remove(&c->ts);
            assert(c->pq_idx < pq.size());
            assert(pq.peek(c->pq_idx) == &c->ts);
            pq.remove_at(c->pq_idx);
            container_pool.destroy(c);
        }
    }

    std::size_t size() const noexcept {return pq.size();}
    bool empty() const noexcept 
    {
        if(pq.empty() ^ hm.empty()) assert(false);
        return pq.empty();
    }
};

}