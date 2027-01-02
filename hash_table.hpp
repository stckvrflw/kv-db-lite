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
#include <cassert>
#include <utility>
#include <optional>
#include <variant>
#include <stdexcept>
#include <array>

namespace kvdblite
{

// src: https://planetmath.org/goodhashtableprimes
inline constexpr const std::array<std::size_t, 26> prime_growth_factor
{
    53,
    97,
    193,
    389,
    769,
    1543,
    3079,
    6151,
    12289,
    24593,
    49157,
    98317,
    196613,
    393241,
    786433,
    1572869,
    3145739,
    6291469,
    12582917,
    25165843,
    50331653,
    100663319,
    201326611,
    402653189,
    805306457,
    1610612741
};

struct V_placeholder {};

template<class K>
struct bucket0
{
    K *key;
    unsigned long long hashval;
    unsigned hop_info = 0;
    char home = -1;

    bucket0() = default;

    template<class V>
    bucket0(K *key, V &&value, unsigned long long hashval, char home) 
    noexcept: key(key), hashval(hashval), home(home) {}

    inline void swap(bucket0 &other) noexcept
    {
        using std::swap;
        swap(key, other.key);
        swap(hashval, other.hashval);
        swap(home, other.home);
        // hop_info is omitted on purpose
    }
};

template<class K, class V>
struct bucket1
{
    K key;
    V value;
    unsigned long long hashval;
    unsigned hop_info = 0;
    char home = -1;

    bucket1() = default;

    bucket1(K &&key, V &&value, unsigned long long hashval, char home)
    noexcept(std::is_nothrow_move_constructible_v<K> && std::is_nothrow_move_constructible_v<V>):
    key(std::move(key)), value(std::move(value)), hashval(hashval), home(home) {}

    inline void swap(bucket1 &other) noexcept(std::is_nothrow_swappable_v<K> && std::is_nothrow_swappable_v<V>)
    {
        using std::swap;
        swap(key, other.key);
        swap(value, other.value);
        swap(hashval, other.hashval);
        swap(home, other.home);
        // bucket does not own hop_info
    }
};

template<class K>
struct bucket1<K, V_placeholder>
{
    static constexpr V_placeholder value{};
    K key;
    unsigned long long hashval;
    unsigned hop_info = 0;
    char home = -1;

    bucket1() = default;

    template<class V = V_placeholder>
    bucket1(K &&key, V &&value, unsigned long long hashval, char home)
    noexcept(std::is_nothrow_move_constructible_v<K>):
    key(std::move(key)), hashval(hashval), home(home) {}

    inline void swap(bucket1 &other) noexcept(std::is_nothrow_swappable_v<K>)
    {
        using std::swap;
        swap(key, other.key);
        swap(hashval, other.hashval);
        swap(home, other.home);
        // bucket does not own hop_info
    }
};

template<class K>
inline void swap(bucket0<K> &a, bucket0<K> &b) noexcept
{
    a.swap(b);
}

template<class K, class V>
inline void swap(bucket1<K,V> &a, bucket1<K,V> &b) noexcept(noexcept(a.swap(b)))
{
    a.swap(b);
}

template<class K, class V>
struct owning 
{
    static constexpr bool value = 1;
    using bucket    = bucket1<K,V>;
    using Arg       = K const &;
    using Ret       = std::optional<V>;
    using RetInsert = bool;
    using ArgInsert = std::pair<K,V>;
};

template<class K>
struct owning<K, V_placeholder>
{
    static constexpr bool value = 1;
    using bucket    = bucket1<K,V_placeholder>;
    using Arg       = K const &;
    using Ret       = std::optional<V_placeholder>;
    using RetInsert = bool;
    using ArgInsert = std::pair<K,V_placeholder>;
};

template<class K, class V = V_placeholder>
requires (std::is_same_v<V, V_placeholder>)
struct non_owning 
{
    static constexpr bool value = 0;
    using bucket    = bucket0<K>;
    using Arg       = K const*const;
    using Ret       = K*;
    using RetInsert = K*;
    using ArgInsert = std::pair<K*,V>;
};

template
<
    typename K, 
    template<class,class> class policy = non_owning, 
    class V = V_placeholder, 
    class hash_f = std::hash<K>, 
    int H = 8, 
    bool use_prime_growth = true
>
requires 
(
    H > 0 && 
    H <= 32 && 
    std::is_nothrow_invocable_v<hash_f,K> && 
    (std::is_same_v<policy<K,V>,owning<K,V>> || std::is_same_v<policy<K,V>,non_owning<K,V>>)
)
class hopscotch_map: policy<K,V>
{
    public:
    using traits    = policy<K,V>;
    using bucket    = traits::bucket;
    using Arg       = traits::Arg;
    using Ret       = traits::Ret;
    using RetInsert = traits::RetInsert;
    using ArgInsert = traits::ArgInsert;

    private:
    static constexpr bool is_owning = traits::value;

    template<class U, class v>
    friend class zset;

    private:
    std::vector<bucket> v__;
    std::size_t size__;
    double load_factor__;
    [[no_unique_address]] std::conditional_t<use_prime_growth,unsigned char,std::monostate> pg_idx;

    struct resolve_return
    {
        inline constexpr auto operator()(auto const &if_own, auto const &if_non_own) const noexcept -> decltype(auto)
        {
            if constexpr(is_owning) return if_own;
            else return if_non_own;
        }
    };

    inline auto hash(auto const &key) const noexcept 
    {
        if constexpr(is_owning) return hash_f{}(key);
        else return hash_f{}(*key);
    }

    inline unsigned long long hash_correction(unsigned long long hv) const noexcept
    {return hv % v__.size();}

    RetInsert insert__(ArgInsert &&arg, unsigned long long hashval) noexcept(noexcept(rehash()))
    {
        bucket newbucket(std::move(arg.first),std::move(arg.second),hashval,0);
        auto &key = newbucket.key;

        AGAIN:
        std::size_t i = hash_correction(hashval);
        bool is_key_equal = hashval != v__[i].hashval ? false : is_key_eq(v__[i].key,key);
        if(v__[i].home == -1)
        {
            kvdblite::swap(v__[i], newbucket);
            v__[i].hop_info |= 1;
            ++size__;

            return resolve_return{}(true, v__[i].key);
        }
        else if(is_key_equal)
        {
            return resolve_return{}(false, v__[i].key);
        }
        else
        {
            std::size_t j = (i + 1) % v__.size();
            std::size_t ji_dist = 1;
            while(v__[j].home != -1 && j != i)
            {
                is_key_equal = hashval != v__[j].hashval ? false : is_key_eq(v__[j].key,key);
                if(is_key_equal)
                {
                    return resolve_return{}(false, v__[j].key);
                }
                j = (j+1) % v__.size();
                ++ji_dist;
            }
            if(j == i || current_load() > load_factor__)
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
                
                kvdblite::swap(v__[j], v__[k]);
                v__[j].home += dist;

                j = k;
                ji_dist -= dist;
            }

            newbucket.home = ji_dist;
            kvdblite::swap(v__[j], newbucket);
            auto &local_hop_info = v__[i].hop_info;
            assert(((local_hop_info >> v__[j].home) & 1) != 1);
            local_hop_info |= (1 << v__[j].home);

            ++size__;
            return resolve_return{}(true, v__[j].key);
        }
        std::unreachable();
    }

    void rehash() noexcept(!use_prime_growth)
    {
        std::vector<bucket> tmp;

        if constexpr(use_prime_growth)
        {
            ++pg_idx;
            if(pg_idx >= prime_growth_factor.size()) 
            throw std::logic_error("Next prime growth is beyond limit.\n"); // for now
            tmp.resize(prime_growth_factor[pg_idx]);
        }
        else tmp.resize(v__.size() * 2 + 1);

        tmp.swap(v__);
        std::size_t lim = size__ + 1;
        size__ = 0;

        std::size_t cnt = 0;
        for(auto &b: tmp)
        {
            if(b.home != -1) 
            {
                V value;
                if constexpr(is_owning)
                value = std::move(b.value);

                this->insert__({std::move(b.key), std::move(value)}, b.hashval);
                if(++cnt == lim) break;
            }
        }
    }

    inline bool is_key_eq(K const *const a, K const *const b) const noexcept
    {
        return a ? *a == *b : false;
    }

    inline bool is_key_eq(K const &a, K const &b) const noexcept
    {
        return a == b;
    }

    public:
    hopscotch_map() noexcept: size__(0), load_factor__(0.75)
    {
        if constexpr(use_prime_growth)
        {
            pg_idx = 0;
            v__.resize(prime_growth_factor[pg_idx]);
        }
        else
        v__.resize(1);
    }
    hopscotch_map(std::size_t nbuckets) noexcept(!use_prime_growth): size__(0), load_factor__(0.75)
    {
        if constexpr(use_prime_growth)
        {
            pg_idx = std::lower_bound(prime_growth_factor.begin(), prime_growth_factor.end(), nbuckets) - prime_growth_factor.begin();
            if(nbuckets > prime_growth_factor[pg_idx]) pg_idx += 1;
            if(pg_idx >= prime_growth_factor.size()) throw std::logic_error("Requested prime size is beyond limit."); // for now
            v__.resize(prime_growth_factor[pg_idx]);
        }
        else
        v__.resize(nbuckets);
    }
    hopscotch_map(hopscotch_map const &other) = delete;
    hopscotch_map &operator=(hopscotch_map const &other) = delete;

    inline void swap(hopscotch_map &other) noexcept
    {
        using std::swap;
        swap(v__, other.v__);
        swap(size__, other.size__);
        swap(load_factor__, other.load_factor__);
        if constexpr(use_prime_growth)
        swap(pg_idx, other.pg_idx);
    }

    RetInsert insert(ArgInsert arg) 
    noexcept(noexcept(insert__(std::declval<ArgInsert&&>(),std::declval<unsigned long long>())))
    {
        unsigned long long hashval = hash_f{}(arg.first);

        return insert__(std::move(arg), hashval);
    }

    template<class U = V, std::enable_if_t<is_owning && std::is_same_v<U, V_placeholder>, int> = 0>
    RetInsert insert(Arg arg) noexcept(noexcept(insert__(std::declval<std::pair<Arg,V_placeholder>>(), std::declval<unsigned long long>())))
    {
        unsigned long long hashval = hash_f{}(arg);

        return insert__({arg, U{}}, hashval);
    }

    template<bool non_owning = !is_owning, std::enable_if_t<non_owning, int> = 0>
    RetInsert insert(K *arg) 
    noexcept(noexcept(insert__(std::pair{std::declval<K*>(),std::declval<V>()},std::declval<unsigned long long>())))
    {
        unsigned long long hashval = hash_f{}(*arg);

        return insert__({arg, V{}}, hashval);
    }

    Ret lookup(Arg key) const noexcept
    {
        unsigned long long hashval = hash(key);

        std::size_t i = hash_correction(hashval);
        auto hop_info = v__[i].hop_info;
        while(hop_info)
        {
            int constexpr bitlen = std::countl_zero(static_cast<decltype(bucket::hop_info)>(0));
            int offset = bitlen - (std::countl_zero(hop_info) + 1);
            auto curr = (i+offset)%v__.size();
            
            if(v__[curr].home != -1) 
            {
                bool is_key_equal = hashval != v__[curr].hashval ? false : is_key_eq(v__[curr].key,key);
                
                if(is_key_equal)
                {
                    Ret value;
                    if constexpr(is_owning) value = v__[curr].value;

                    return resolve_return{}(value, v__[curr].key);
                }
            }

            hop_info &= ~(1 << offset);
        }

        return resolve_return{}(std::nullopt, static_cast<K*>(nullptr));
    }

    RetInsert remove(Arg key) noexcept
    {
        unsigned long long hashval = hash(key);

        std::size_t i = hash_correction(hashval);
        auto hop_info = v__[i].hop_info;
        while(hop_info)
        {
            int constexpr bitlen = std::countl_zero(static_cast<decltype(bucket::hop_info)>(0));
            int offset = bitlen - (std::countl_zero(hop_info) + 1);
            auto curr = (i+offset)%v__.size();
            
            if(v__[curr].home != -1)
            {
                bool is_key_equal = hashval != v__[curr].hashval ? false : is_key_eq(v__[curr].key,key);

                if(is_key_equal)
                {
                    auto &local_hop_info = v__[i].hop_info;
                    assert(((local_hop_info >> offset) & 1) == 1);
                    local_hop_info &= ~(1 << offset);

                    v__[curr].home = -1;

                    auto unroll_factor = [](int n) consteval
                    {
                        switch(n)
                        {
                            case 32: return 4; break;
                            case 16: return 2; break;
                            case 8:
                            case 4:
                            case 2:
                            default: return 1; break;
                        }
                        
                        std::unreachable();
                    };
                    
                    auto orig = curr;
                    // unbounded delete backward propagation
                    REPEAT:
                    #pragma unroll unroll_factor(H)
                    for(int j = 1; j < H; ++j)
                    {
                        std::size_t n = (curr+j) % v__.size();
                        std::size_t n_home = std::min(n-v__[n].home, v__.size()+n-v__[n].home);
                        if(v__[n].home != -1 && (curr >= n_home && curr < n_home + H))
                        {
                            assert(hash_correction(v__[n].hashval) == n_home);
                            
                            auto &local_hop_info = v__[n_home].hop_info;
                            local_hop_info &= ~(1 << v__[n].home);
                            local_hop_info |= (1 << (curr-n_home));
                            v__[n].home = curr-n_home;
                            
                            kvdblite::swap(v__[n], v__[curr]);
                            
                            curr = n;
                            if(curr == orig) [[unlikely]]
                            goto DONE;
                            goto REPEAT;
                        }
                    }

                    DONE:
                    --size__;
                    return resolve_return{}(true, v__[curr].key);
                }
            }

            hop_info &= ~(1 << offset);
        }

        return resolve_return{}(false, static_cast<K*>(nullptr));
    }

    // template<class U = V, std::enable_if_t<is_owning && std::is_same_v<U, V_placeholder>, int> = 0>
    template<class U = V>
    requires(is_owning && std::is_same_v<U, V_placeholder>)
    bool contains(Arg key) const noexcept
    {
        return lookup(key) != std::nullopt;
    }

    std::size_t capacity() const noexcept
    {return v__.size();}

    std::size_t size() const noexcept
    {return size__;}

    bool empty() const noexcept
    {return size__ == 0;}

    double current_load() const noexcept
    {return static_cast<double>(size__) / v__.size();}

    double load_factor() const noexcept
    {return load_factor__;}

    void load_factor(double new_load_factor) noexcept
    {load_factor__ = new_load_factor;}
};

template<typename K, template<class,class> class policy, class V, class hash_f, int H, bool use_prime_growth>
inline void swap(hopscotch_map<K,policy,V,hash_f,H,use_prime_growth> &a, hopscotch_map<K,policy,V,hash_f,H,use_prime_growth> &b) noexcept
{
    a.swap(b);
}

}