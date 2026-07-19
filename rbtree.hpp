#pragma once

#include <stdexcept>
#include <utility>

#define offset_of(class, field) \
    (reinterpret_cast<unsigned long long>(&((class*)0)->field))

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
    RBCOLOR color;

    rbnode(): p(nullptr), l(nullptr), r(nullptr), color(RBCOLOR::BLACK) {}
    rbnode(RBCOLOR color): p(nullptr), l(nullptr), r(nullptr), color(color) {}

    inline void set_black() noexcept {color = RBCOLOR::BLACK;}
    inline void set_red() noexcept {color = RBCOLOR::RED;}

    inline bool is_red() const noexcept {return color == RBCOLOR::RED;}
    inline bool is_black() const noexcept {return color == RBCOLOR::BLACK;}

    inline void inherit_color(rbnode const *const other) noexcept {color = other->color;}
};

template<class T>
concept Comparator = std::is_invocable_r_v<int, T, rbnode*, rbnode*>;

template<Comparator Comp>
class rbtree
{
    public:
    rbnode *root;
    private:
    std::size_t size__;
    Comp comp;

    using is_comp_nonthrowing = std::is_nothrow_invocable_r<int,Comp,rbnode*,rbnode*>;

    void rotl(rbnode *pivot) noexcept
    {
        auto parent = pivot->p;
        auto innergc = pivot->r->l;

        auto tmp = pivot->r;
        pivot->r = innergc;
        tmp->l = pivot;

        pivot->p = tmp;
        tmp->p = parent;

        if(!parent) this->root = tmp;
        else if(parent->l == pivot) parent->l = tmp;
        else parent->r = tmp;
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
        
        if(!parent) this->root = tmp;
        else if(parent->l == pivot) parent->l = tmp;
        else parent->r = tmp;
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
        while(n->is_black())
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
    rbtree(Comp comp): root(nullptr), size__(0), comp(comp) {}

    std::size_t size() const noexcept {return size__;}

    rbnode *search(rbnode *prox) const noexcept(is_comp_nonthrowing::value)
    {
        rbnode *curr = root;
        while(curr)
        {
            int res = comp(curr, prox);
            switch(res)
            {
                case -1: curr = curr->r; break;
                case 0 : return curr; break;
                case 1 : curr = curr->l; break;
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
            currp = curr;

            int res = comp(curr, n);
            switch(res)
            {
                case -1: curr = curr->r; break;
                [[unlikely]] case 0: return nullptr; break;// no duplicates allowed -- handle later
                case 1: curr = curr->l; break;
                default: std::unreachable();
            }
        }

        n->p = currp;
        n->set_red();

        if(!currp) this->root = n;
        else if(comp(currp,n) == -1) currp->r = n;
        else currp->l = n;
        
        restore_rbinvariant_insert(n);
        ++size__;
        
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

        if(!found->l) 
        {
            deleted = found->r;
            moveto(found, deleted);
        }
        else if(!found->r) 
        {
            deleted = found->l;
            moveto(found, deleted);
        }
        else
        {
            tmp = next_inorder(found->r);
            deleted = tmp->r;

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
        return found;
    }
};