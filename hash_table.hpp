#pragma once

#include <vector>
#include <cassert>
#include <utility>
#include <functional>

inline const std::vector<std::size_t> prime_growth_factor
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

struct bucket
{
    void *key;
    unsigned long long hashval;
    unsigned hop_info = 0;
    char home = -1;
};

// hopscotch_map is a non-owning hash table
template<typename K, class hash_f = std::hash<K>, int H = 8, bool use_prime_growth = true>
requires (H > 0 && H <= 32 && std::is_nothrow_invocable_v<hash_f,K>)
class hopscotch_map
{
    template<class U, class v>
    friend class zset;

    template<typename k,class hf,int h,bool upg>
    requires (h > 0 && h <= 32 && std::is_nothrow_invocable_v<hf,k>)
    friend class hopscotch_map;

    private:
    std::vector<bucket> v__;
    std::size_t size__;
    double load_factor__;
    std::function<unsigned long long(K)> hash_func;
    [[no_unique_address]] std::conditional_t<use_prime_growth,unsigned char,std::monostate> pg_idx;

    inline unsigned long long hash_correction(unsigned long long hv) const noexcept
    {return hv % v__.size();}

    K *insert__(K *key, unsigned long long hashval) noexcept(noexcept(rehash()))
    {
        AGAIN:
        std::size_t i = hash_correction(hashval);
        bool is_key_equal = hashval != v__[i].hashval ? false : is_key_eq(reinterpret_cast<K*>(v__[i].key),key);
        if(v__[i].home == -1)
        {
            v__[i].hashval = hashval;
            v__[i].key = key;
            v__[i].home = 0;
            v__[i].hop_info |= 1;
            ++size__;
            return key;
        }
        else if(is_key_equal)
        {
            return reinterpret_cast<K*>(v__[i].key);
        }
        else
        {
            std::size_t j = (i + 1) % v__.size();
            std::size_t ji_dist = 1;
            while(v__[j].home != -1 && j != i)
            {
                is_key_equal = hashval != v__[j].hashval ? false : is_key_eq(reinterpret_cast<K*>(v__[j].key),key);
                if(is_key_equal)
                {
                    return reinterpret_cast<K*>(v__[j].key);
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
                
                v__[j].hashval = v__[k].hashval;
                v__[j].key = v__[k].key;
                v__[j].home = v__[k].home + dist;

                j = k;
                ji_dist -= dist;
            }

            v__[j].hashval = hashval;
            v__[j].key = key;
            v__[j].home = ji_dist;

            auto &local_hop_info = v__[i].hop_info;
            assert(((local_hop_info >> v__[j].home) & 1) != 1);
            local_hop_info |= (1 << v__[j].home);

            ++size__;
            return key;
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
                this->insert__(reinterpret_cast<K*>(b.key), b.hashval);
                if(++cnt == lim) break;
            }
        }
    }

    inline bool is_key_eq(K const*const &a, K const*const &b) const noexcept
    {return a ? *a == *b : false;}

    public:
    hopscotch_map() noexcept: size__(0), load_factor__(0.75), hash_func(hash_f{})
    {
        if constexpr(use_prime_growth)
        {
            pg_idx = 0;
            v__.resize(prime_growth_factor[pg_idx]);
        }
        else
        v__.resize(1);
    }
    hopscotch_map(std::size_t nbuckets) noexcept(!use_prime_growth): size__(0), load_factor__(0.75), hash_func(hash_f{})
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

    template<class hf>
    inline void swap(hopscotch_map<K,hf,H,use_prime_growth> &other) noexcept
    {
        using std::swap;
        swap(v__, other.v__);
        swap(size__, other.size__);
        swap(load_factor__, other.load_factor__);
        swap(hash_func, other.hash_func);
    }

    K *insert(K *key) noexcept(noexcept(insert__(std::declval<K*>(),std::declval<unsigned long long>())))
    {
        auto hashval = hash_func(*key);
        return insert__(key, hashval);
    }

    K *lookup(K const *const key) const noexcept
    {
        auto hashval = hash_func(*key);
        std::size_t i = hash_correction(hashval);
        auto hop_info = v__[i].hop_info;
        while(hop_info)
        {
            int constexpr bitlen = std::countl_zero(static_cast<decltype(bucket::hop_info)>(0));
            int offset = bitlen - (std::countl_zero(hop_info) + 1);
            auto curr = (i+offset)%v__.size();
            bool is_key_equal = hashval != v__[curr].hashval ? false : is_key_eq(reinterpret_cast<K*>(v__[curr].key),key);
            
            if(is_key_equal) return reinterpret_cast<K*>(v__[curr].key);

            hop_info &= ~(1 << offset);
        }

        return nullptr;
    }

    K *remove(K const *const key) noexcept
    {
        auto hashval = hash_func(*key);
        std::size_t i = hash_correction(hashval);
        auto hop_info = v__[i].hop_info;
        while(hop_info)
        {
            int constexpr bitlen = std::countl_zero(static_cast<decltype(bucket::hop_info)>(0));
            int offset = bitlen - (std::countl_zero(hop_info) + 1);
            auto curr = (i+offset)%v__.size();
            bool is_key_equal = hashval != v__[curr].hashval ? false : is_key_eq(reinterpret_cast<K*>(v__[curr].key),key);

            if(is_key_equal)
            {
                auto &local_hop_info = v__[i].hop_info;
                assert(((local_hop_info >> offset) & 1) == 1);
                local_hop_info &= ~(1 << offset);

                v__[curr].home = -1;
                auto ret = v__[curr].key;
                v__[curr].key = nullptr;
                
                --size__;
                return reinterpret_cast<K*>(ret);
            }

            hop_info &= ~(1 << offset);
        }

        return nullptr;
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

template<class k, class hf, int H, bool upg, class kk, class hhff, int HH, bool uuppgg>
inline void swap(hopscotch_map<k,hf,H,upg> &a, hopscotch_map<kk,hhff,HH,uuppgg> &b) noexcept
{
    static_assert(false, "Can only swap if pointer type(k), bucket size(H) and growth method are the same.");
}

template<class k, class hf, int H, bool upg, class hhff>
inline void swap(hopscotch_map<k,hf,H,upg> &a, hopscotch_map<k,hhff,H,upg> &b) noexcept
{
    a.swap(b);
}

template<class k, class hf, int H, bool upg>
inline void swap(hopscotch_map<k,hf,H,upg> &a, hopscotch_map<k,hf,H,upg> &b) noexcept
{
    a.swap(b);
}