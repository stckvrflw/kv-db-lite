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

#include <cstddef>
#include <utility>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include "common.hpp"
#include "rbtree.hpp"

namespace kvdblite
{

template<class V>
requires(sizeof(V) >= 8)
class mempool
{
    private:
    struct lane
    {
        struct node
        {
            node *next;
        };

        std::size_t capacity;
        std::byte *pool;
        node *head;
        lane *prev;
        lane *next;
        rbnode rbn;

        struct rbcomp
        {
            inline constexpr RBCOMP operator()(rbnode const *const a, rbnode const *const b) const noexcept
            {
                using enum RBCOMP;

                auto pool_a = get_field(lane,rbn,a,pool);
                auto pool_b = get_field(lane,rbn,b,pool);

                if(pool_a < pool_b) return LESS;
                else if(pool_a > pool_b) return GREATER;

                return EQUAL;
            }
        };

        lane() noexcept: prev(nullptr), next(nullptr) {}
        lane(lane const &) = delete;
        lane &operator=(lane const &) = delete;

        lane(std::size_t capacity) noexcept: prev(nullptr), next(nullptr), capacity(capacity)
        {
            pool = reinterpret_cast<std::byte*>(std::aligned_alloc(alignof(V), capacity * sizeof(V)));
            head = reinterpret_cast<node*>(pool);

            node *curr = head;
            for(std::size_t i = 0; i < capacity-1; ++i)
            {
                curr->next = reinterpret_cast<node*>(pool + (i+1)*sizeof(V));
                curr = curr->next;
            }
            curr->next = nullptr;
        }

        node *lease_one() noexcept
        {
            if(!head) return nullptr;

            node *ret = head;
            head = head->next;
            return ret;
        }

        void evict(void *ptr) noexcept
        {
            reinterpret_cast<node*>(ptr)->next = head;
            head = reinterpret_cast<node*>(ptr);
        }

        bool is_resident(void *ptr) const noexcept
        {
            return 
            reinterpret_cast<std::byte*>(ptr) >= pool &&
            reinterpret_cast<std::byte*>(ptr) < pool + capacity*sizeof(V) &&
            reinterpret_cast<std::uintptr_t>(ptr) % alignof(V) == 0;
        }

        ~lane()
        {
            if(reinterpret_cast<std::uintptr_t>(pool) > 0 && reinterpret_cast<std::uintptr_t>(pool) < 0x0000800000000000ull)
            {
            if constexpr(std::is_destructible_v<V>)
            {
            node *curr = head;
            while(curr)
            {
                node *next = curr->next;
                std::memset(curr, 0, sizeof(V));
                curr = next;
            }
            
            void *sentinel = __builtin_alloca_with_align_and_max(sizeof(V), alignof(V), sizeof(V));
            std::memset(sentinel, 0, sizeof(V));
            for(std::size_t i = 0; i < capacity-1; ++i)
            {
                V *curr = reinterpret_cast<V*>(pool) + i;
                if(std::memcmp(curr, sentinel, sizeof(V)))
                curr->~V();
            }
            }

            std::free(pool);
            }

            if(prev) prev->next = next;
            if(next) next->prev = prev;

            next = prev = nullptr;
        }
    };

    std::size_t size__;
    std::size_t capacity;
    lane *lane_head;
    lane *lane_tail;
    lane dud0;
    lane dud1;
    rbtree<typename lane::rbcomp> lane_addrs;

    void try_recycle__() noexcept
    {
        if(lane_addrs.size() - 2 <= 1) return;

        lane_head->next->prev = nullptr;
        lane_tail->next = lane_head;
        lane_head->prev = lane_tail;
        lane_head = lane_head->next;
        lane_tail = lane_tail->next;
        lane_tail->next = nullptr;
    }

    void try_promote__(lane *lane_curr) noexcept
    {
        if(lane_addrs.size() - 2 <= 1) return;
        if(lane_curr == lane_head) return;

        if(lane_curr->prev) lane_curr->prev->next = lane_curr->next;
        if(lane_curr->next) lane_curr->next->prev = lane_curr->prev;
        if(lane_curr == lane_tail) lane_tail = lane_curr->prev;
        lane_curr->prev = nullptr;
        lane_curr->next = lane_head;
        lane_head = lane_curr;
    }

    void try_extend__()
    {
        lane *newlane = new lane(capacity);
        if(!newlane) return;

        newlane->next = lane_head;
        newlane->next->prev = newlane;
        lane_head = newlane;

        lane_addrs.insert(&newlane->rbn);
    }

    void *allocate() noexcept(noexcept(try_extend__()))
    {
        auto for_lease = lane_head->lease_one();
        if(!for_lease) 
        {
            try_recycle__();
            for_lease = lane_head->lease_one();
        }

        if(!for_lease)
        {
            try_extend__();
            for_lease = lane_head->lease_one();
        }

        if(!for_lease) 
        return nullptr;
        
        ++size__;
        return for_lease;
    }
    
    void deallocate(void *tenant)
    {
        lane *prox = reinterpret_cast<lane*>(__builtin_alloca_with_align_and_max(sizeof(lane), alignof(lane), sizeof(lane)));
        prox->pool = reinterpret_cast<std::byte*>(tenant);

        rbnode *it = lane_addrs.lower_bound(&prox->rbn);
        if(tenant < reinterpret_cast<void*>(get_field(lane,rbn,it,pool))) it = lane_addrs.offset_traverse(it, -1);

        lane *lord = container_of(lane,rbn,it);
        if(!lord || !lord->is_resident(tenant))
        {
            std::stringstream ss;
            ss << std::hex << "Object " << tenant << " is not allocated by mempool " << this << ". ";
            if(lord)
            {
                ss << std::hex << "Nearest lane " << lord->pool << " distance " 
                << std::dec << reinterpret_cast<std::uintptr_t>(tenant)-reinterpret_cast<std::uintptr_t>(lord->pool) 
                << " bytes.";
            }
            throw std::runtime_error(ss.str());
        }
        
        reinterpret_cast<V*>(tenant)->~V();
        lord->evict(tenant);

        --size__;
        try_promote__(lord);
    }

    public:
    mempool() = delete;
    mempool(mempool const &) = delete;
    mempool &operator=(mempool const &) = delete;
    mempool(std::size_t capacity) noexcept: capacity(capacity), size__(0)
    {
        assert(capacity > 0);
        lane_head = lane_tail = new lane(capacity);
        dud0.pool = reinterpret_cast<std::byte*>(0);
        dud1.pool = reinterpret_cast<std::byte*>(0x0000800000000000ull);

        lane_addrs.insert(&lane_head->rbn);
        lane_addrs.insert(&dud0.rbn);
        lane_addrs.insert(&dud1.rbn);
    }

    ~mempool()
    {
        lane *curr = lane_head;
        while(curr)
        {
            lane *next = curr->next;
            delete curr;
            curr = next;
        }
    }

    template<typename ...Args>
    V *construct(Args&& ...args) noexcept(std::is_nothrow_constructible_v<V, Args...> && noexcept(allocate()))
    {
        void *loc = allocate();
        if(!loc) return nullptr;

        return new(loc) V(std::forward<Args>(args)...);
    }

    void destroy(V *v)
    {
        if(!v) return;

        deallocate(v);
    }

    template<class T>
    bool operator==(mempool<T> const &other)
    {
        return false;
    }

    bool operator==(mempool const &other)
    {
        return capacity == other.capacity;
    }

    std::size_t numpools() const noexcept
    {
        return lane_addrs.size() - 2;
    }

    std::size_t size() const noexcept
    {
        return size__;
    }
};

}