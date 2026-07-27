#pragma once

#include <vector>
#include <new>
#include <cmath>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <utility>
#include "exception.hpp"

struct hashtnode
{
    unsigned long long hashval = 0;
};

template<typename KCompEq, int H = 8>
requires (H <= 32)
class hopscotch_map
{
    private:
    struct bucket
    {
        hashtnode *node = nullptr;
        unsigned hop_info = 0;
        char home = -1;
    };
    std::vector<bucket> v__;
    std::size_t size__;
    KCompEq kcompeq;

    using is_kcompeq_nonthrowing = std::is_nothrow_invocable_r<bool,KCompEq,hashtnode*,hashtnode*>;

    inline unsigned long long hash_correction(unsigned long long hv) const noexcept
    {return hv % v__.size();}

    void rehash() noexcept(is_kcompeq_nonthrowing::value)
    {
        std::vector<bucket> tmp(v__.size() * 2 + 1);
        tmp.swap(v__);
        std::size_t lim = size__ + 1;
        size__ = 0;

        std::size_t cnt = 0;
        for(auto &b: tmp)
        {
            if(b.home != -1) 
            {
                this->insert(b.node);
                if(++cnt == lim) break;
            }
        }
    }

    public:
    hopscotch_map() = delete;
    hopscotch_map(std::size_t nbuckets, KCompEq comp): kcompeq(comp), size__(0)
    {
        v__.resize(nbuckets);
    }

    hashtnode *insert(hashtnode *hn) noexcept(is_kcompeq_nonthrowing::value)
    {
        AGAIN:
        std::size_t i = hash_correction(hn->hashval);
        bool is_key_equal = kcompeq(v__[i].node, hn);
        if(v__[i].home == -1)
        {
            v__[i].node = hn;
            v__[i].home = 0;
            v__[i].hop_info |= 1;
            ++size__;
            return hn;
        }
        else if(is_key_equal)
        {
            return v__[i].node;
        }
        else
        {
            std::size_t j = (i + 1) % v__.size();
            std::size_t ji_dist = 1;
            while(v__[j].home != -1 && j != i)
            {
                is_key_equal = kcompeq(v__[j].node, hn);
                if(is_key_equal)
                {
                    return v__[j].node;
                }
                j = (j+1) % v__.size();
                ++ji_dist;
            }
            if(j == i)
            {
                rehash();
                goto AGAIN;
            }
            
            while(ji_dist >= H)
            {
                std::size_t k = std::min(j-1, v__.size()-1);

                unsigned dist = 1;
                while(dist < H)
                {
                    if(v__[k].home + dist < H) break;
                    k = std::min(k-1, v__.size()-1);
                    ++dist;
                }
                if(dist >= H)
                {
                    rehash();
                    goto AGAIN;
                }

                std::size_t local_home = std::min(k-v__[k].home, v__.size()+k-v__[k].home);
                auto &local_hop_info = v__[local_home].hop_info;
                local_hop_info &= ~(1u << v__[k].home);
                local_hop_info |= (1u << (v__[k].home + dist));
                
                v__[j].node = v__[k].node;
                v__[j].home = v__[k].home + dist;

                j = k;
                ji_dist -= dist;
            }

            v__[j].node = hn;
            v__[j].home = ji_dist;

            auto &local_hop_info = v__[i].hop_info;
            assert(((local_hop_info >> v__[j].home) & 1) != 1);
            local_hop_info |= (1 << v__[j].home);

            ++size__;
            return hn;
        }
        std::unreachable();
    }

    hashtnode *lookup(hashtnode *hn) const noexcept(is_kcompeq_nonthrowing::value)
    {
        std::size_t i = hash_correction(hn->hashval);
        auto hop_info = v__[i].hop_info;
        while(hop_info)
        {
            int constexpr bitlen = std::countl_zero(static_cast<decltype(bucket::hop_info)>(0));
            int offset = bitlen - (std::countl_zero(hop_info) + 1);
            auto curr = (i+offset)%v__.size();
            bool is_key_equal = kcompeq(v__[curr].node, hn);
            
            if(is_key_equal) return v__[curr].node;

            hop_info &= ~(1 << offset);
        }

        return nullptr;
    }

    hashtnode *remove(hashtnode *hn) noexcept(is_kcompeq_nonthrowing::value)
    {
        std::size_t i = hash_correction(hn->hashval);
        auto hop_info = v__[i].hop_info;
        while(hop_info)
        {
            int constexpr bitlen = std::countl_zero(static_cast<decltype(bucket::hop_info)>(0));
            int offset = bitlen - (std::countl_zero(hop_info) + 1);
            auto curr = (i+offset)%v__.size();
            bool is_key_equal = kcompeq(v__[curr].node, hn);

            if(is_key_equal)
            {
                auto &local_hop_info = v__[i].hop_info;
                assert(((local_hop_info >> offset) & 1) == 1);
                local_hop_info &= ~(1 << offset);

                v__[curr].home = -1;
                auto ret = v__[curr].node;
                v__[curr].node = nullptr;
                
                --size__;
                return ret;
            }

            hop_info &= ~(1 << offset);
        }

        return nullptr;
    }

    std::size_t capacity() const noexcept
    {return v__.size();}

    std::size_t size() const noexcept
    {return size__;}

    double load_factor() const noexcept
    {return static_cast<double>(size__) / v__.size();}
};