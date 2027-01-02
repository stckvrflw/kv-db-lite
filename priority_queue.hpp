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

#include <vector>
#include <utility>
#include <limits>

namespace kvdblite
{

template<class T>
requires(requires{std::declval<T>() > std::declval<T>();})
struct greater
{
    inline constexpr bool operator()(T const &a, T const &b) const noexcept(noexcept(a > b))
    {return a > b;}
};

template<class T, class comp, bool is_comp_nonthrowing=false>
class priority_queue_owning
{
    protected:
    std::vector<T> v;
    
    virtual std::size_t propagate_up(std::size_t i) noexcept(std::is_nothrow_swappable_v<T> && is_comp_nonthrowing)
    {
        while(i > 0) 
        {
            std::size_t p = (i-1) / 2;
            if(comp{}(v[i], v[p])) break;

            std::swap(v[p],v[i]);
            i = p;
        }

        return i;
    }

    virtual std::size_t propagate_down(std::size_t i, T const &last) noexcept(std::is_nothrow_swappable_v<T> && is_comp_nonthrowing)
    {
        if(!v.empty() && i < v.size())
        {
            v[i] = last;

            while(2*i+1 < v.size())
            {
                auto tmp = 2*i + 1;
                if(2*i+2 < v.size() && !comp{}(v[2*i+2],v[tmp])) tmp = 2*i+2;
                
                if(comp{}(v[tmp],v[i])) break;
                
                std::swap(v[tmp],v[i]);
                i = tmp;
            }
        }

        return i;
    }

    public:
    priority_queue_owning() = default;
    priority_queue_owning(std::size_t initial_size) 
    noexcept(noexcept(v.reserve(std::declval<typename std::vector<T>::size_type>()))) 
    {v.reserve(initial_size);}

    std::size_t push(T const &t) noexcept(
        noexcept(v.push_back(t)) &&
        noexcept(propagate_up(std::declval<std::size_t>()))
    )
    {
        v.push_back(t);

        return propagate_up(v.size()-1);
    }

    T peek() const noexcept
    {
        return v[0];
    }

    T peek(std::size_t i) const noexcept
    {
        return v[i];
    }

    std::size_t pop() noexcept(noexcept(propagate_down(std::declval<std::size_t>(), std::declval<T>())) && noexcept(v.back()))
    {
        T last = v.back();
        v.pop_back();
        return propagate_down(0, last);
    }

    std::size_t remove_at(std::size_t i) noexcept(
        noexcept(v.back()) &&
        noexcept(propagate_down(std::declval<std::size_t>(), std::declval<T>()))
    )
    {
        T last = v.back();
        v.pop_back();
        return propagate_down(i, last);
    }

    std::size_t update_at(std::size_t i, T const &newv) noexcept(
        noexcept(propagate_up(std::declval<std::size_t>())) &&
        noexcept(propagate_down(std::declval<std::size_t>(), std::declval<T>())) &&
        is_comp_nonthrowing
    )
    {
        v[i] = newv;
        if(i - 1 == std::numeric_limits<std::size_t>::max()) // check for unsigned underflow
        return propagate_down(i, newv);
        else
        {
            auto p = (i-1)/2;
            if(p >= 0 && comp{}(v[p],v[i])) return propagate_up(i);
            else return propagate_down(i, newv);
        }

        std::unreachable();
    }

    std::size_t size() const noexcept
    {return v.size();}

    bool empty() const noexcept
    {return v.empty();}
};

template<class T, class comp, bool is_comp_nonthrowing=false, bool propagate_idx = false, class Container=void>
class priority_queue_nonowning: public priority_queue_owning<T,comp,is_comp_nonthrowing>
{
    static_assert(std::is_pointer_v<T>, "NonOwning variant must be pointer types.");
    using parent = priority_queue_owning<T,comp,is_comp_nonthrowing>;
    using parent::v;

    private:
    template<class U, class Cont = Container>
    requires(requires{
        Cont::ts;
        Cont::pq_idx;
    })
    inline void field_assign(U const *const ptr, decltype(Cont::pq_idx) i) const noexcept
    {
        static_assert(std::is_same_v<decltype(Cont::ts),U>, "Container and sentinel mismatch.");
        ((Cont*)((char*)ptr - reinterpret_cast<unsigned long long>(&((Cont*)0)->ts)))->pq_idx = i;
    }
    
    std::size_t propagate_up(std::size_t i) noexcept(std::is_nothrow_swappable_v<T> && is_comp_nonthrowing) override
    {
        if constexpr(propagate_idx)
        field_assign(v[i], i);

        while(i > 0) 
        {
            std::size_t p = (i-1) / 2;
            if(comp{}(v[i], v[p])) break;

            std::swap(v[p],v[i]);

            if constexpr(propagate_idx)
            {
            field_assign(v[p], i);
            field_assign(v[i], p);
            }

            i = p;
        }

        return i;
    }

    std::size_t propagate_down(std::size_t i, T const &last) noexcept(std::is_nothrow_swappable_v<T> && is_comp_nonthrowing) override
    {
        if(i >= v.size()) return i;
        
        v[i] = last;
        if constexpr(propagate_idx)
        field_assign(v[i], i);

        while(2*i+1 < v.size())
        {
            auto tmp = 2*i + 1;
            if(2*i+2 < v.size() && !comp{}(v[2*i+2],v[tmp])) tmp = 2*i+2;
            
            if(comp{}(v[tmp],v[i])) break;
            
            std::swap(v[tmp],v[i]);

            if constexpr(propagate_idx) 
            {
            field_assign(v[tmp], i);
            field_assign(v[i], tmp);
            }

            i = tmp;
        }

        return i;
    }

    public:
    priority_queue_nonowning() = default;
    priority_queue_nonowning(std::size_t initial_size) 
    noexcept(noexcept(v.reserve(std::declval<typename std::vector<T>::size_type>()))) 
    {v.reserve(initial_size);}

    std::size_t push(T t) noexcept(
        noexcept(v.push_back(t)) &&
        noexcept(propagate_up(std::declval<std::size_t>()))
    )
    {
        v.push_back(t);

        return propagate_up(v.size()-1);
    }

    T pop() noexcept(noexcept(propagate_down(std::declval<std::size_t>(), std::declval<T>())) && noexcept(v.back()))
    {
        T ret = v[0];
        T last = v.back();
        v.pop_back();
        propagate_down(0, last);
        return ret;
    }

    std::size_t update_at(std::size_t i, T const &newv) noexcept(
        noexcept(propagate_up(std::declval<std::size_t>())) &&
        noexcept(propagate_down(std::declval<std::size_t>(), std::declval<T>())) &&
        is_comp_nonthrowing
    )
    {
        return parent::update_at(i, newv);
    }

    std::size_t update_at(std::size_t i, std::remove_pointer_t<T> const &newv) noexcept(
        noexcept(propagate_up(std::declval<std::size_t>())) &&
        noexcept(propagate_down(std::declval<std::size_t>(), std::declval<T>())) &&
        is_comp_nonthrowing
    )
    {
        *v[i] = newv;
        return parent::update_at(i, v[i]);
    }
};

template<class T, class comp = greater<T>, bool propagate_idx = false, class Container = void>
class priority_queue
: public priority_queue_owning<T, comp, std::is_nothrow_invocable_r_v<bool,comp,T const&, T const&>>
{
    static_assert(!std::is_pointer_v<T>, "Partial specialization error.");
    static_assert(std::is_invocable_r_v<bool, comp, T const &, T const &>, 
        "Owning variant. Comparator must be nonmodifying.");
    static_assert(!propagate_idx && std::is_same_v<Container, void>,
        "Owning variant. Cannot propagate index.");

    using is_comp_nonthrowing = std::is_nothrow_invocable_r<bool, comp, T const &, T const &>;
    using parent = priority_queue_owning<T, comp, is_comp_nonthrowing::value>;
    
    public:
    priority_queue() = default;
    priority_queue(std::size_t initial_size) noexcept(std::is_nothrow_constructible_v<parent,std::size_t>): parent(initial_size) {}
};

template<class T, class comp, bool propagate_idx, class Container>
class priority_queue<T*,comp, propagate_idx, Container>
: public priority_queue_nonowning<T*, comp, std::is_nothrow_invocable_r_v<bool,comp,T const*const,T const*const>,propagate_idx,Container>
{
    static_assert(std::is_invocable_r_v<bool, comp, T const * const, T const * const>, 
        "NonOwning variant. Comparator must be nonmodifying");
    static_assert(!propagate_idx || !std::is_same_v<Container, void>,
        "NonOwning variant. Propagating index requires non void container.");
    
    using is_comp_nonthrowing = std::is_nothrow_invocable_r<bool,comp,T const*const,T const*const>;
    using parent = priority_queue_nonowning<T*,comp,is_comp_nonthrowing::value,propagate_idx,Container>;
    
    public:
    priority_queue() = default;
    priority_queue(std::size_t initial_size) noexcept(std::is_nothrow_constructible_v<parent,std::size_t>): parent(initial_size) {}
    priority_queue(priority_queue const &other) = delete;
    priority_queue &operator=(priority_queue const &other) = delete;
};

}