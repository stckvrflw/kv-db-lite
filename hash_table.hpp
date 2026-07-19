#pragma once

#include <vector>
#include <new>
#include <cmath>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <optional>
#include "exception.hpp"

template<typename K>
requires ((std::is_fundamental_v<K> && (sizeof(K) == 4 || sizeof(K) == 8)) || std::is_convertible_v<K, std::string_view>)
inline unsigned long long hash(K key, int p) noexcept
{
    unsigned long long res = 0;

    if constexpr(std::is_same_v<K, std::string> || std::is_same_v<K, std::string_view>)
    {
        res = std::hash<std::string_view>{}(key) % p;
    }
    else
    {
        auto constexpr magic = 11400714819323198549ull;
        res = (key * magic) >> p;
    }

    return res;
}

template<typename K, typename V, int H = 8>
requires (H <= 32)
class hopscotch_map
{
    private:
    struct bucket
    {
        V val;
        K key;
        unsigned hop_info;
        char home = -1;
    };
    std::vector<bucket> v__;
    std::size_t size__;
    int p__;

    public:
    hopscotch_map() = delete;
    hopscotch_map(std::size_t nbuckets)
    {
        assert(nbuckets > 0 && (nbuckets & (nbuckets-1)) == 0); // power of two
        v__.resize(nbuckets);

        if constexpr(std::is_same_v<K, std::string> || std::is_same_v<K, std::string_view>)
        {
            p__ = v__.size();
        }
        else
        {
            p__ = std::countl_zero(nbuckets) + 1;
        }

        size__ = 0;
    }

    void insert(K key, V val)
    {
        std::size_t i = hash(key,p__);
        if(v__[i].home == -1)
        {
            v__[i].val = val;
            v__[i].key = key;
            v__[i].home = 0;
            v__[i].hop_info = 1;
            ++size__;
        }
        else if(v__[i].key == key)
        {
            v__[i].val = val;
        }
        else
        {
            std::size_t j = (i + 1) % v__.size();
            std::size_t ji_dist = 1;
            while(v__[j].home != -1 && j != i)
            {
                if(v__[j].key == key)
                {
                    v__[j].val = val;
                    return;
                }
                j = (j+1) % v__.size();
                ++ji_dist;
            }
            if(j == i) throw hash_table_full_exception("Table full."); // deal with this later -- rehash
            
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

                if(dist >= H) throw hash_table_full_exception("no swap candidates exist."); // same

                std::size_t local_home = std::min(k-v__[k].home, v__.size()+k-v__[k].home);
                auto &local_hop_info = v__[local_home].hop_info;
                local_hop_info &= ~(1u << v__[k].home);
                local_hop_info |= (1u << (v__[k].home + dist));
                
                v__[j].val = v__[k].val;
                v__[j].key = v__[k].key;
                v__[j].home = v__[k].home + dist;

                j = k;
                ji_dist -= dist;
            }

            v__[j].val = val;
            v__[j].key = key;
            v__[j].home = ji_dist;

            auto &local_hop_info = v__[i].hop_info;
            assert(((local_hop_info >> v__[j].home) & 1) != 1);
            local_hop_info |= (1 << v__[j].home);

            ++size__;
        }
    }

    std::optional<V> lookup(K key)
    {
        std::size_t i = hash(key, p__);
        auto hop_info = v__[i].hop_info;
        while(hop_info)
        {
            int constexpr bitlen = std::countl_zero(static_cast<decltype(bucket::hop_info)>(0));
            int offset = bitlen - (std::countl_zero(hop_info) + 1);
            auto curr = (i+offset)%v__.size();
            if(key == v__[curr].key) 
            {
                return v__[curr].val;
            }
            hop_info &= ~(1 << offset);
        }

        return {};
    }

    bool remove(K key)
    {
        std::size_t i = hash(key, p__);
        auto hop_info = v__[i].hop_info;
        while(hop_info)
        {
            int constexpr bitlen = std::countl_zero(static_cast<decltype(bucket::hop_info)>(0));
            int offset = bitlen - (std::countl_zero(hop_info) + 1);
            auto curr = (i+offset)%v__.size();
            if(key == v__[curr].key)
            {
                auto &local_hop_info = v__[i].hop_info;
                assert(((local_hop_info >> offset) & 1) == 1);
                local_hop_info &= ~(1 << offset);

                v__[curr].home = -1;
                if constexpr(std::is_same_v<K, std::string> || std::is_same_v<K, std::string_view>)
                v__[curr].key = "";
                else
                v__[curr].key = -1;
                
                --size__;
                return true;
            }
            hop_info &= ~(1 << offset);
        }

        return false;
    }

    std::size_t capacity()
    {return v__.capacity();}

    std::size_t size()
    {return size__;}

    double load_factor()
    {return static_cast<double>(size__) / v__.capacity();}
};