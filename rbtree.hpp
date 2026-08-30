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
#include <functional>

namespace kvdblite
{

enum class RBCOLOR: char
{
    RED,
    BLACK
};

struct rbnode
{
    rbnode *p;
    rbnode *l;
    rbnode *r;
    int count;
    RBCOLOR color;

    rbnode() noexcept: p(nullptr), l(nullptr), r(nullptr), count(1), color(RBCOLOR::BLACK) {}
    rbnode(RBCOLOR color) noexcept: p(nullptr), l(nullptr), r(nullptr), count(1), color(color) {}

    inline void set_black() noexcept {color = RBCOLOR::BLACK;}
    inline void set_red() noexcept {color = RBCOLOR::RED;}

    inline bool is_red() const noexcept {return color == RBCOLOR::RED;}
    inline bool is_black() const noexcept {return color == RBCOLOR::BLACK;}

    inline void inherit_color(rbnode const *const other) noexcept {color = other->color;}
};

enum class RBCOMP
{
    LESS = -2,
    LESS_EQ,
    EQUAL,
    GREATER_EQ,
    GREATER
};

template<class T>
concept Comparator = std::is_invocable_r_v<RBCOMP, T, rbnode const*const, rbnode const*const>;

class rbtree
{
    template<class U, class V>
    friend class zset;

    public:
    rbnode *root;
    private:
    std::size_t size__;
    std::function<RBCOMP(rbnode const*const,rbnode const*const)> comp;

    using is_comp_nonthrowing = std::is_nothrow_invocable_r<RBCOMP,decltype(comp),rbnode const*const,rbnode const*const>;

    inline void count_update(rbnode *n) noexcept
    {if(n) n->count = 1 + (n->l?n->l->count:0) + (n->r?n->r->count:0);}

    inline void count_update_propagate(rbnode *n) noexcept
    {
        while(n)
        {
            count_update(n);
            n = n->p;
        }
    }

    void rotl(rbnode *pivot) noexcept
    {
        auto parent = pivot->p;
        auto innergc = pivot->r->l;

        auto tmp = pivot->r;
        pivot->r = innergc;
        tmp->l = pivot;

        pivot->p = tmp;
        tmp->p = parent;
        if(innergc) innergc->p = pivot;

        if(!parent) this->root = tmp;
        else if(parent->l == pivot) parent->l = tmp;
        else parent->r = tmp;

        count_update(pivot);
        count_update(tmp);
    }

    void rotr(rbnode *pivot) noexcept
    {
        auto parent = pivot->p;
        auto innergc = pivot->l->r;

        auto tmp = pivot->l;
        pivot->l = innergc;
        tmp->r = pivot;
        
        pivot->p = tmp;
        tmp->p = parent;
        if(innergc) innergc->p = pivot;
        
        if(!parent) this->root = tmp;
        else if(parent->l == pivot) parent->l = tmp;
        else parent->r = tmp;

        count_update(pivot);
        count_update(tmp);
    }

    void restore_rbinvariant_insert(rbnode *n) noexcept
    {
        // p: parent, u: uncle, gp: grandparent
        while(n)
        {
            auto p = n->p;
            if(p == nullptr || p->is_black()) break;

            auto gp = p->p;
            if(gp == nullptr)
            {
                p->set_black();
                break;
            }
            auto u = p == gp->r ? gp->l : gp->r;

            if(u && u->is_red())
            {
                u->set_black();
                p->set_black();
                gp->set_red();

                n = gp;
            }
            else if(p == gp->l)
            {
                if(n == p->r) 
                {
                    rotl(p);
                    p = n;
                }
                rotr(gp);

                p->set_black();
                gp->set_red();
                break;
            }
            else if(p == gp->r)
            {
                if(n == p->l)
                { 
                    rotr(p);
                    p = n;
                }
                rotl(gp);

                p->set_black();
                gp->set_red();
                break;
            }
        }
    }

    void restore_rbinvariant_remove(rbnode *n) noexcept
    {
        if(!n) return;
        rbnode *s = nullptr; // sibling
        while(n && n->is_black())
        {
            if(n == n->p->l)
            {
                s = n->p->r; 
                if(s->is_red())
                {
                    s->set_black();
                    n->p->set_red();
                    rotl(n->p);
                    s = n->p->r;
                }

                if(s->l->is_black() && s->r->is_black())
                {
                    s->set_red();
                    n = n->p;
                }
                else
                {
                    if(s->r->is_black())
                    {
                        s->l->set_black();
                        s->set_red();
                        rotr(s);
                        s = n->p->r;
                    }
                    s->inherit_color(n->p);
                    n->p->set_black();
                    s->r->set_black();
                    rotl(n->p);
                    break;
                }
            }
            else
            {
                s = n->p->l;
                if(s->is_red())
                {
                    s->set_black();
                    n->p->set_red();
                    rotr(n->p);
                    s = n->p->l;
                }

                if(s->r->is_black() && s->l->is_black())
                {
                    s->set_red();
                    n = n->p;
                }
                else
                {
                    if(s->l->is_black())
                    {
                        s->r->set_black();
                        s->set_red();
                        rotl(s);
                        s = n->p->l;
                    }
                    s->inherit_color(n->p);
                    n->p->set_black();
                    s->l->set_black();
                    rotr(n->p);
                    break;
                }
            }
        }
        n->set_black();
    }

    public:
    rbtree() = delete;
    template<Comparator Comp>
    rbtree(Comp comp) noexcept: root(nullptr), size__(0), comp(comp) {}
    rbtree(rbtree const &other) = delete;
    rbtree& operator=(rbtree const &other) = delete;

    void swap(rbtree &other) noexcept
    {
        using std::swap;
        swap(root, other.root);
        swap(size__, other.size__);
        swap(comp, other.comp);
    }

    std::size_t size() const noexcept {return size__;}

    rbnode *search(rbnode *prox) const noexcept(is_comp_nonthrowing::value)
    {
        rbnode *curr = root;
        while(curr)
        {
            using enum RBCOMP;

            switch(comp(curr, prox))
            {
                case LESS: curr = curr->r; break;
                case EQUAL : return curr; break;
                case GREATER : curr = curr->l; break;
                default: std::unreachable();
            }
        }

        return nullptr;
    }

    rbnode *insert(rbnode *n) noexcept(is_comp_nonthrowing::value)
    {
        rbnode *curr = root;
        rbnode *currp = nullptr;
        while(curr)
        {
            using enum RBCOMP;

            currp = curr;
            switch(comp(curr, n))
            {
                case LESS: curr = curr->r; break;
                [[unlikely]] case EQUAL: return nullptr; break;// no duplicates allowed -- handle later
                case GREATER: curr = curr->l; break;
                default: std::unreachable();
            }
        }

        n->p = currp;
        n->set_red();

        if(!currp) this->root = n;
        else if(comp(currp,n) == RBCOMP::LESS) currp->r = n;
        else currp->l = n;
        
        restore_rbinvariant_insert(n);
        ++size__;

        count_update_propagate(n);
        
        return n;
    }

    rbnode *remove(rbnode *prox) noexcept(is_comp_nonthrowing::value)
    {
        rbnode *found = search(prox);
        if(!found) return nullptr;

        auto moveto = [this](rbnode *to, rbnode *from) __attribute__((always_inline))
        {
            if(!to->p) this->root = from;
            else if(to == to->p->l) to->p->l = from;
            else to->p->r = from;

            if(from) from->p = to->p;
        };

        auto next_inorder = [](rbnode *n) __attribute__((always_inline))
        {
            if(!n) return n;

            while(n->l) n = n->l;
            return n;
        };

        rbnode *tmp = found;
        rbnode *deleted = nullptr;
        rbnode *deletedp = nullptr;
        if(!found->l) 
        {
            deleted = found->r;
            if(deleted)
            deletedp = deleted->p;
            else deletedp = tmp->p;
            if(deletedp) --deletedp->count;
            moveto(found, deleted);
        }
        else if(!found->r) 
        {
            deleted = found->l;
            if(deleted)
            deletedp = deleted->p;
            else deletedp = tmp->p;
            if(deletedp) --deletedp->count;
            moveto(found, deleted);
        }
        else
        {
            tmp = next_inorder(found->r);
            deleted = tmp->r;
            if(deleted)
            deletedp = deleted->p;
            else deletedp = tmp->p;
            if(deletedp) --deletedp->count;

            if(tmp != found->r)
            {
                moveto(tmp, deleted);
                tmp->r = found->r;
                tmp->r->p = tmp;
            }

            moveto(found, tmp);
            tmp->l = found->l;
            tmp->l->p = tmp;
            tmp->inherit_color(found);
        }

        if(tmp->is_black())
        restore_rbinvariant_remove(deleted);
        
        --size__;
        found->p = found->l = found->r = nullptr;

        if(deletedp)
        count_update_propagate(deletedp);
        else count_update(this->root);

        return found;
    }

    rbnode *select0(rbnode *s, int i) const noexcept
    {
        int p = s->l ? s->l->count+1 : 1;
        if(i == p) return s;
        else if(i < p) return select0(s->l, i);
        else return select0(s->r, i-p);
        std::unreachable();
    }

    // rank is 1-based
    rbnode *select1(int rank) const noexcept
    {
        auto size = [](rbnode *s)__attribute__((always_inline)){return s ? s->count: 0;};

        rbnode *curr = this->root;
        int sum = size(curr->l) + 1;
        while(curr)
        {
            if(sum == rank) return curr;
            else if(rank < sum) curr = curr->l;
            else 
            {
                rank -= sum;
                curr = curr->r;
            }
            
            if(curr) sum = size(curr->l) + 1;
        }

        return nullptr;
    }

    rbnode *offset_traverse(rbnode *s, int off) const noexcept(is_comp_nonthrowing::value)
    {
        auto size = [](rbnode *s)__attribute__((always_inline)){return s ? s->count : 0;};
        if(!s) return nullptr;

        while(off)
        {
            if(!s) break;

            if(off > 0)
            {
                if(off > size(s->r))
                {
                    rbnode *p = s->p;
                    while(p && comp(p,s) != RBCOMP::GREATER) p = p->p;
                    if(!p) return nullptr;
                    off -= size(s->r) + 1;
                    s = p;
                }
                else
                {
                    if(!s->r) return nullptr;
                    int gcl = size(s->r->l) + 1;
                    off -= gcl;
                    s = s->r;
                }
            }
            else if(off < 0)
            {
                if(off < -size(s->l))
                {
                    rbnode *p = s->p;
                    while(p && comp(p,s) != RBCOMP::LESS) p = p->p;
                    if(!p) return nullptr;
                    off += size(s->l) + 1;
                    s = p;
                }
                else
                {
                    if(!s->l) return nullptr;
                    int gcr = size(s->l->r) + 1;
                    off += gcr;
                    s = s->l;
                }
            }
        }
        return s;
    }
    
    int get_rank(rbnode *n) const noexcept(is_comp_nonthrowing::value)
    {
        if(!n) return -1;

        int rank = 1;
        if(n->l) rank += n->l->count;

        rbnode *p = n->p;
        while(p)
        {
            if(comp(p,n) == RBCOMP::LESS) rank += (p->l ? p->l->count : 0) + 1;
            p = p->p;
        }

        return rank;
    }

    rbnode *lower_bound(rbnode *prox) const noexcept(is_comp_nonthrowing::value)
    {
        rbnode *curr = root;
        while(curr)
        {
            using enum RBCOMP;

            switch(comp(curr, prox))
            {
                case LESS: 
                {
                    if(!curr->r || comp(curr->r, prox) == GREATER) return curr;
                    else curr = curr->r; 
                }break;
                case EQUAL: return curr; break; // assume no duplicates
                case GREATER: 
                {
                    if(!curr->l || comp(curr->l, prox) == LESS) return curr;
                    else curr = curr->l;
                }break;
                default: std::unreachable();
            }
        }

        return nullptr;
    }
};

inline void swap(rbtree &a, rbtree &b) noexcept
{
    a.swap(b);
}

}