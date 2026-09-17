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

#include <atomic>
#include <memory>
#include <new>
#include <thread>
#include <optional>

#ifndef NTHREADS
#define NTHREADS 16
#endif

#ifdef LF_QUEUE_COUNTER
extern std::atomic<std::size_t> numpops;
extern std::atomic<std::size_t> numpush;
extern std::atomic<std::size_t> nconstruct;
extern std::atomic<std::size_t> ndestruct;
extern std::atomic<std::size_t> registered_hazard;
extern std::atomic<std::size_t> put_hazards;
extern std::atomic<std::size_t> immediate_delete;
extern std::atomic<std::size_t> envelopes;
extern std::atomic<std::size_t> envelopes_delete;
extern std::atomic<std::size_t> nullreturns;
#endif

namespace kvdblite
{

class hazard_ptr_owner;

static bool is_ptr_free(void*) noexcept;

class alignas(std::hardware_constructive_interference_size) hazard_ptr
{
    friend class hazard_ptr_owner;
    friend bool is_ptr_free(void*) noexcept;

private:
    std::atomic<void*> addr;
    alignas(std::hardware_destructive_interference_size)
    std::atomic<std::thread::id> owner;

public:
    hazard_ptr() noexcept
    {
        addr.store(nullptr, std::memory_order_seq_cst);
        owner.store(std::thread::id(), std::memory_order_seq_cst);
    }

private:
    bool try_claim() noexcept
    {
        auto old = std::thread::id();
        return owner.compare_exchange_strong(old, std::this_thread::get_id(), std::memory_order_seq_cst, std::memory_order_relaxed);
    }
    void release() noexcept
    {
        addr.store(nullptr, std::memory_order_seq_cst);
        owner.store(std::thread::id(), std::memory_order_seq_cst);
    }
};

inline std::array<hazard_ptr, NTHREADS+1> hazard_ptrs;

class hazard_ptr_owner
{
private:
    hazard_ptr *hp;

    hazard_ptr_owner()
    {
        for(auto &hptr: hazard_ptrs)
        {
            if(hptr.try_claim())
            {
                hp = &hptr;
#ifdef LF_QUEUE_COUNTER
                registered_hazard.fetch_add(1, std::memory_order_relaxed);
#endif
                return;
            }
        }

        throw std::runtime_error("not enough hazard pointers for current thread pool.");
    }
    
public:
    hazard_ptr_owner(hazard_ptr_owner const &) = delete;
    hazard_ptr_owner &operator=(hazard_ptr_owner const &) = delete;
    ~hazard_ptr_owner()
    {
        hp->release();
    }
    static hazard_ptr_owner &get_one()
    {
        thread_local static hazard_ptr_owner inst;
        return inst;
    }
    void put_hazard(void *ptr) noexcept
    {
        hp->addr.store(ptr, std::memory_order_seq_cst);
#ifdef LF_QUEUE_COUNTER
        put_hazards.fetch_add(1, std::memory_order_relaxed);
#endif
    }
    void release_hazard() noexcept
    {
        hp->addr.store(nullptr, std::memory_order_seq_cst);
    }
};

static bool is_ptr_free(void *addr) noexcept
{
    for(auto &hptr: hazard_ptrs)
    {
        if(hptr.addr.load(std::memory_order_seq_cst) == addr) 
        {
            return false;
        }
    }
    return true;
}

template<class V>
class alignas(std::hardware_constructive_interference_size) lf_queue
{
private:
    struct alignas(std::hardware_constructive_interference_size) node
    {
        std::atomic<V*> data;
        alignas(std::hardware_destructive_interference_size) 
        std::atomic<node*> next;

        node() noexcept: data(nullptr), next(nullptr) 
        {
#ifdef LF_QUEUE_COUNTER
            nconstruct.fetch_add(1, std::memory_order_relaxed);
#endif
        }
        ~node()
        {
#ifdef LF_QUEUE_COUNTER
            ndestruct.fetch_add(1, std::memory_order_relaxed);
#endif
        }
    };
    struct delete_envelope
    {
        node *n;
        delete_envelope *next;

        delete_envelope() = delete;
        delete_envelope(node *old) noexcept: n(old), next(nullptr) 
        {
#ifdef LF_QUEUE_COUNTER
            envelopes.fetch_add(1, std::memory_order_relaxed);
#endif
        }
        ~delete_envelope()
        {
            delete n;
        }
    };

    std::atomic<node*> head;
    alignas(std::hardware_destructive_interference_size) 
    std::atomic<node*> tail;
    alignas(std::hardware_destructive_interference_size) 
    std::atomic<delete_envelope*> delete_list;
    alignas(std::hardware_destructive_interference_size)
    std::atomic<std::size_t> size__;

    void append_for_later(delete_envelope *dv) noexcept
    {
        dv->next = delete_list.load(std::memory_order_acquire);
        while(!delete_list.compare_exchange_weak(dv->next, dv, std::memory_order_acq_rel, std::memory_order_acquire));
    }

    void try_delete_list() noexcept
    {
        delete_envelope *dv = delete_list.exchange(nullptr, std::memory_order_acq_rel);
        while(dv)
        {
            delete_envelope *next = dv->next;
            if(is_ptr_free(dv->n)) 
            {
                delete dv;
#ifdef LF_QUEUE_COUNTER
                envelopes_delete.fetch_add(1, std::memory_order_relaxed);
#endif
            }
            else append_for_later(dv);
            dv = next;
        }
    }

public:
    lf_queue()
    {
        node *newnode = new node();
#ifdef LF_QUEUE_COUNTER
        nconstruct.fetch_sub(1, std::memory_order_relaxed);
#endif
        head.store(newnode, std::memory_order_release);
        tail.store(newnode, std::memory_order_release);
        delete_list.store(nullptr, std::memory_order_release);
        size__.store(0, std::memory_order_release);
    }

    std::optional<V> pop()
    {
        auto &hazard_handle = hazard_ptr_owner::get_one();
        node *old_head = head.load(std::memory_order_acquire);
        
        while(old_head != tail.load(std::memory_order_acquire))
        {
            hazard_handle.put_hazard(old_head);
            node *tmp = head.load(std::memory_order_acquire);
            if(old_head == tmp && old_head != tail.load(std::memory_order_acquire))
            {
                if(head.compare_exchange_strong(old_head, old_head->next.load(std::memory_order_acquire), std::memory_order_release, std::memory_order_acquire))
                {
                    std::unique_ptr<V> res(old_head->data.load(std::memory_order_acquire));
                    
                    hazard_handle.release_hazard();
                    if(is_ptr_free(old_head)) 
                    {
#ifdef LF_QUEUE_COUNTER
                        immediate_delete.fetch_add(1, std::memory_order_relaxed);
#endif
                        delete old_head;
                    }
                    else
                    {
                        delete_envelope *envelope = new delete_envelope(old_head);
                        append_for_later(envelope);
                    }
                    
                    try_delete_list();
                    size__.fetch_sub(1, std::memory_order_release);

                    return std::move(*res);
                }
            }
            else
            {
                hazard_handle.release_hazard();
                old_head = head.load(std::memory_order_acquire);
            }
        }
        
        hazard_handle.release_hazard();
        try_delete_list();
#ifdef LF_QUEUE_COUNTER
        nullreturns.fetch_add(1, std::memory_order_relaxed);
#endif
        return std::nullopt;
    }

    void push(V v)
    {
        V *newv = new V(std::move(v));
        node *new_tail = new node();

        auto &hazard_handle = hazard_ptr_owner::get_one();
        
        auto set_tail = [this](node *&old_tail, node *new_tail)__attribute__((always_inline))
        {
            node *curr = old_tail;
            while(!tail.compare_exchange_weak(old_tail, new_tail, std::memory_order_acq_rel, std::memory_order_acquire) && old_tail == curr);
        };

        node *old_tail = tail.load(std::memory_order_acquire);
        while(true)
        {
            hazard_handle.put_hazard(old_tail);
            V *old_data = nullptr;
            node *tmp = tail.load(std::memory_order_acquire);
            if(old_tail == tmp && old_tail->data.compare_exchange_strong(old_data, newv, std::memory_order_release, std::memory_order_relaxed))
            {
                node *old_next = nullptr;
                if(!old_tail->next.compare_exchange_weak(old_next, new_tail, std::memory_order_acq_rel, std::memory_order_acquire))
                {
                    delete new_tail;
#ifdef LF_QUEUE_COUNTER
                    ndestruct.fetch_sub(1, std::memory_order_relaxed);
                    nconstruct.fetch_sub(1, std::memory_order_relaxed);
#endif
                    new_tail = old_next;
                }
                
                set_tail(old_tail, new_tail);
                size__.fetch_add(1, std::memory_order_release);
                hazard_handle.release_hazard();
                break;
            }
            else if(old_tail != tmp)
            {
                hazard_handle.release_hazard();
                old_tail = tail.load(std::memory_order_acquire);
            }
            else
            {
                node *old_next = nullptr;
                if(old_tail->next.compare_exchange_strong(old_next, new_tail, std::memory_order_acq_rel, std::memory_order_acquire))
                {
                    old_next = new_tail;
                    new_tail = new node();
                }
                
                set_tail(old_tail, old_next);
                hazard_handle.release_hazard();
            }
        }
    }
    
    std::size_t size() const noexcept
    {
        return size__.load(std::memory_order_acquire);
    }
    
    bool empty1() const noexcept
    {
        return head.load(std::memory_order_acquire) == tail.load(std::memory_order_acquire);
    }

    bool empty() const noexcept
    {
        return size__.load(std::memory_order_acquire) == 0;
    }
};

}