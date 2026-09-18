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
#include <stop_token>
#include <thread>
#include <future>
#include <type_traits>
#include <vector>

#include "lf_queue.hpp"

namespace kvdblite
{

class awaitable
{
private:
    struct impl_base
    {
        virtual void call() = 0;
        virtual ~impl_base() {}
    };

    std::unique_ptr<impl_base> impl;
    template<class F>
    struct impl_type: impl_base
    {
        F f;
        impl_type(F &&f): f(std::move(f)) {}
        virtual void call() override {f();}
    };

    public:
    awaitable() = default;
    template<class F>
    awaitable(F &&f)
    {
        impl_type<F> *func = new impl_type<F>(std::move(f));
        impl = std::unique_ptr<impl_base>(func);
    }
    awaitable(awaitable &&other): impl(std::move(other.impl)) {}
    awaitable &operator=(awaitable &&other)
    {
        impl = std::move(other.impl);
        return *this;
    }
    awaitable(awaitable const &) = delete;
    awaitable &operator=(awaitable const &) = delete;

    void operator()(){impl->call();}
};


class alignas(std::hardware_constructive_interference_size) threadpool
{
private:
    alignas(std::hardware_destructive_interference_size)
    lf_queue<awaitable> work_queue;
    alignas(std::hardware_destructive_interference_size)
    std::vector<std::jthread> workers;
    alignas(std::hardware_destructive_interference_size)
    std::vector<std::stop_source> sigstops;
    alignas(std::hardware_destructive_interference_size)
    std::atomic<bool> done;
    alignas(std::hardware_destructive_interference_size)
    unsigned const nworkers;

    static constexpr std::size_t NWORKERS_MAX = 128;
    
    void worker_thread(std::stop_token st)
    {
        while(!st.stop_requested() && !done.load())
        {
            std::optional<awaitable> task = work_queue.pop();
            if(task.has_value())
            {
                (*task)();
            }
            else
            {
                std::this_thread::yield();
            }
        }
    }

public:
    threadpool(): threadpool(4) {}
    threadpool(unsigned nworkers): done(false), nworkers(nworkers)
    {
        try
        {
            workers.reserve(NWORKERS_MAX);
            sigstops.reserve(NWORKERS_MAX);
            for(unsigned i = 0; i < nworkers; ++i)
            {
                sigstops.emplace_back();
                workers.emplace_back(&threadpool::worker_thread, this, sigstops.back().get_token());
            }
        }
        catch(...)
        {
            done = true;
            throw;
        }
    }
    ~threadpool()
    {
        // drain queue before purging
        while(!work_queue.empty());
        done = true;
        for(auto &sigstop: sigstops)
        {
            sigstop.request_stop();
        }
    }

    template<class F>
    std::future<std::invoke_result_t<F>> submit(F &&f)
    {
        using result_type = std::invoke_result_t<F>;
        std::packaged_task<result_type()> task(std::move(f));
        std::future<result_type> res(task.get_future());
        work_queue.push(std::move(task));

        return res;
    }

    unsigned num_workers() const noexcept
    {return nworkers;}

    std::size_t num_tasks() const noexcept
    {return work_queue.size();}

    bool empty() const noexcept
    {return work_queue.empty();}

    void inc1_worker()
    {
        if(workers.size() < NWORKERS_MAX)
        {
            sigstops.emplace_back();
            workers.emplace_back(&threadpool::worker_thread, this, sigstops.back().get_token());
        }
    }

    void dec1_worker()
    {
        sigstops.back().request_stop();
        // workers.back().detach();

        sigstops.pop_back();
        workers.pop_back();
    }
};

}