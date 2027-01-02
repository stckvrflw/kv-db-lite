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

#include <utility>
#include <shared_mutex>
#include <mutex>

#include "common.hpp"
#include "hash_table.hpp"
#include "rbtree.hpp"
#include "mempool.hpp"

namespace kvdblite
{

struct znode
{
    double score;
    std::string name;
    rbnode rbn;
};

struct zcomp
{
    inline constexpr RBCOMP operator()(znode const*const z0, znode const*const z1) 
    const noexcept(noexcept(z0->name.compare(z1->name)))
    {
        using enum RBCOMP;

        if(z0 == z1) return EQUAL;
        if(z0->score != z1->score)
        {
            if(z0->score < z1->score) return LESS;
            else return GREATER;
        }
        
        int res = z0->name.compare(z1->name);
        if(res < 0) return LESS;
        else if(res > 0) return GREATER;

        return EQUAL;
    }

    inline constexpr RBCOMP operator()(rbnode const*const rz0, rbnode const*const rz1) 
    const noexcept(noexcept(this->operator()(std::declval<znode*>(),std::declval<znode*>())))
    {
        if(rz0 == rz1) return RBCOMP::EQUAL;
        znode *z0 = container_of(znode,rbn,rz0);
        znode *z1 = container_of(znode,rbn,rz1);
        return this->operator()(z0,z1);
    }
};

template<class HashKey, class TreeComp = zcomp>
class zset
{
    private:
    rbtree<TreeComp> tree;
    hopscotch_map<HashKey> map;
    mempool<znode> znode_pool;
    std::shared_mutex zset_mu;

    znode *zadd(znode *zn) noexcept(
        noexcept(tree.insert(std::declval<rbnode*>())) &&
        noexcept(map.insert(std::declval<HashKey*>())) &&
        noexcept(zlookup(std::declval<std::string>())) &&
        noexcept(zdel(std::declval<znode*>()))
    )
    {
        if(!zn) return nullptr;

        auto inserted = zlookup(zn->name);
        if(inserted && zn != inserted)
        {
            auto deleted = zdel(inserted);
            deleted->score = zn->score;
            inserted = zadd(deleted);
            assert(deleted == inserted);
            return inserted;
        }

        tree.insert(&zn->rbn);
        map.insert(&zn->name);
        return zn;
    }

    public:
    zset() noexcept(std::is_nothrow_constructible_v<decltype(map),std::size_t>): map(1ull), znode_pool(1024) {};
    zset(std::size_t table_size) noexcept(std::is_nothrow_constructible_v<decltype(map),std::size_t>): map(table_size), znode_pool(1024) {}
    zset(zset const &other) = delete;
    zset& operator=(zset const &other) = delete;
    ~zset() = default;

    inline void swap(zset &other) noexcept
    {
        using std::swap;
        swap(tree, other.tree);
        swap(map, other.map);
    }

    znode *zlookup(std::string const &name) const noexcept(noexcept(map.lookup(std::declval<HashKey*>())))
    {
        auto found = map.lookup(&name);
        if(!found) return nullptr;

        return container_of(znode,name,found);
    }

    bool zadd(double score, std::string &&name) noexcept(noexcept(zadd(std::declval<znode*>())))
    {
        auto zn = znode_pool.construct(score, std::move(name));
        if(!zn) return false;

        return zadd(zn) != nullptr;
    }

    znode *zdel(znode *zn) noexcept(noexcept(tree.remove(std::declval<rbnode*>())))
    {
        if(!zn) return nullptr;

        znode *removed = container_of(znode,rbn,tree.remove(&zn->rbn));
        assert(removed == container_of(znode,name,map.remove(&zn->name)));

        znode_pool.destroy(removed);

        return removed;
    }

    //zn must already be in the set, use lookup first
    inline znode *zoffset0(znode *zn, int offset = 0) 
    const noexcept(noexcept(tree.offset_traverse(std::declval<rbnode*>(),std::declval<int>())))
    {
        if(!zn) return nullptr;

        auto found = tree.offset_traverse(&zn->rbn, offset);
        if(!found) return nullptr;
        return container_of(znode,rbn,found);
    }

    //greater or equal, can use a proxy object as argument
    znode *zoffset1(znode *zprox, int offset = 0) 
    const noexcept(
        noexcept(tree.offset_traverse(std::declval<rbnode*>(),std::declval<int>())) && 
        std::is_nothrow_invocable_r_v<int,TreeComp,rbnode*,rbnode*>
    )
    {
        if(!zprox) return nullptr;
        
        rbnode *found = nullptr;
        rbnode *curr = tree.root;

        while(curr)
        {
            using enum RBCOMP;

            switch(TreeComp{}(curr,&zprox->rbn))
            {
                case LESS: curr = curr->r; break;
                case EQUAL: found = curr; goto DONE; break;
                case GREATER:
                {
                    found = curr;
                    curr = curr->l;
                } break;
                default: std::unreachable(); break;
            }
        }
        DONE:
        if(found) found = tree.offset_traverse(found, offset);
        
        return found ? container_of(znode,rbn,found) : nullptr;
    }

    std::vector<znode*> zquery(znode *zprox, int offset, int limit) const
    noexcept(
        noexcept(zoffset0(std::declval<znode*>(), std::declval<int>())) && 
        noexcept(zoffset1(std::declval<znode*>(), std::declval<int>())) &&
        noexcept(zrank(std::declval<znode*>()))
    )
    {
        auto s = zoffset1(zprox,offset);
        if(!s) return {};

        int rank = zrank(s);
        limit = std::min(tree.size()-rank+1,(std::size_t)limit);
        std::vector<znode*> res(limit);
        for(int i = 0; i < limit; ++i)
        {
            res[i] = s;
            s = zoffset0(s,1);
        }

        return res;
    }

    // rank is 1 based
    int zrank(znode *zn) const noexcept(noexcept(tree.get_rank(std::declval<rbnode*>())))
    {
        if(!zn) return -1;
        return tree.get_rank(&zn->rbn);
    }

    // rank is 1 based
    znode *zselect(int rank) const noexcept(noexcept(tree.select1(std::declval<int>())))
    {
        if(rank < 1) return nullptr;
        
        auto selected = tree.select1(rank);
        if(!selected) return nullptr;

        return container_of(znode,rbn,selected);
    }

    std::size_t size() const noexcept
    {return map.size();}

    std::shared_lock<std::shared_mutex> acquire_read_lock()
    {
        return std::shared_lock<std::shared_mutex>(zset_mu);
    }

    std::unique_lock<std::shared_mutex> acquire_write_lock()
    {
        return std::unique_lock<std::shared_mutex>(zset_mu);
    }
};

template<class HashKey, class TreeComp>
inline void swap(zset<HashKey, TreeComp> &a, zset<HashKey, TreeComp> &b) noexcept
{
    a.swap(b);
}

}