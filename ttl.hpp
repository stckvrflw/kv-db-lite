#pragma once

#include <chrono>
#include <utility>
#include <functional>

#include "common.hpp"
#include "priority_queue.hpp"
#include "hash_table.hpp"

using my_timestamp = decltype(std::chrono::steady_clock::now());

class timer
{
    private:
    static constexpr bool propagate_idx = false;
    public:
    struct ts_counter
    {
        my_timestamp ts;
        int counter;
        int pq_idx;

        ts_counter(): ts(my_timestamp{}), counter(0), pq_idx(-1) {}
        ts_counter(my_timestamp ts): ts(ts), counter(0), pq_idx(-1) {}
    };
    struct ts_counter_comp
    {
        inline constexpr bool operator()(my_timestamp const *const a, my_timestamp const *const b) const 
        //noexcept(std::declval<my_timestamp>() > std::declval<my_timestamp>()) 
        // can't use my_timestamp in declval - investigate later
        {
            // return get_field(ts_counter,ts,a,ts) > get_field(ts_counter,ts,a,ts);
            return *a > *b;
        }
    };

    struct hash
    {
        inline constexpr std::size_t operator()(my_timestamp ts) const noexcept
        {
            std::size_t tmp = std::chrono::duration_cast<std::chrono::milliseconds>(ts.time_since_epoch()).count();
            return std::hash<std::size_t>{}(tmp);
        }
    };

    priority_queue<my_timestamp*,ts_counter_comp,propagate_idx,ts_counter> pq;
    hopscotch_map<my_timestamp,hash{},8,true> hm;

    public:
    timer(): hm(1) {}

    void register_epoch(my_timestamp const &ts) noexcept(noexcept(pq.push(std::declval<my_timestamp*>())))
    {
        auto found = hm.lookup(&ts);
        if(!found)
        {
            auto newts = new ts_counter(ts);
            found = hm.insert(&newts->ts);
            auto inserted_idx = pq.push(&newts->ts);
            if constexpr(propagate_idx)
            assert(inserted_idx == newts->pq_idx);
        }
        else
        {
            ++get_field(ts_counter,ts,found,counter);
        }
    }

    my_timestamp next_deadline() noexcept
    {
        return get_field(ts_counter,ts,pq.peek(),ts);
    }

    void advance() noexcept(noexcept(pq.pop()))
    {
        auto tmp = pq.peek(); pq.pop();
        auto deleted = hm.remove(tmp);
    }

    void remove(my_timestamp const &ts)
    {
        auto found = hm.lookup(&ts);
        if(!found) return;

        if(--get_field(ts_counter,ts,found,counter) == 0)
        {
            auto deleted = hm.remove(&ts);
            pq.remove_at(get_field(ts_counter,ts,deleted,pq_idx));
        }
    }

    std::size_t size() const noexcept {return pq.size();}
    bool empty() const noexcept {return pq.empty();}
};