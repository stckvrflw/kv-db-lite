# kv-db-lite
### Key-Value database lite in C++23.

This personal project aims to imitate a limited amount of functionality of Redis, mostly following the guide [build-your-own] with personal changes (for learning purposes).

#### Experience Gained

Aside from some obvious gains (i.e. key-value db design-implementation, algorithms), this project also led into exploration of more advanced techniques of C++:
- intrusive data structures design
- proper swap implementation
- exception propagation with noexcept
- template metaprogramming 
- multithreading

#### Changes compared to original guide:

- epoll vs poll
- hopscotch hash table vs linked list hash table
- red-black tree vs AVL tree
- lock-free mpmc queue with hazard pointer reclamation vs mutex queue
- and numerous implementation choices

#### Implementation Environment

* Gentoo Linux x86-64
* GCC 15.3.0 p8

#### How to execute

* Compile.
    > make all
* Run server.
    >./build/server
* Run client.
    >./build/client

#### Supported operations

###### Key-Value: number in () is opcode
* ( 1) read (get)
> 1 [TABLE_NO] [KEY]
* ( 2) upsert (put)
> 2 [TABLE_NO] [KEY] [VALUE]
* ( 3) delete
> 3 [TABLE_NO] [KEY]

###### Zset:
* ( 4) to_zset (upsert)
> 4 [TABLE_NO] [KEY]
* ( 5) Zadd
> 5 [TABLE_NO] [KEY] [SCORE] [NAME]
* ( 6) Zlookup
> 6 [TABLE_NO] [KEY] [NAME]
* ( 7) Zrem
> 7 [TABLE_NO] [KEY] [NAME]
* ( 8) Zquery (can simulate Zrange)
> 8 [TABLE_NO] [KEY] [SCORE] [NAME] [OFFSET] [LIMIT]
* ( 9) Zrank
> 9 [TABLE_NO] [KEY] [NAME]
* (10) Zselect
> 10 [TABLE_NO] [KEY] [RANK]

Message request format:
[OPCODE] [TABLE_NO] [ARGS...]

Message response format:
[IMMEDIATE_PAYLOAD]

Current implementation provides TABLE_NO [0..16).
The format is space separated string values.
In addition, current implementation also features:
* TTL for client connections and entries.
* batch requests/responses

#### Outlining some implementation choices

- ###### epoll (server.cpp)

    In the original guide, poll is used in monitoring the readiness of client connections. This project opted for epoll after reading that epoll has advantage of scalability due to reporting only ready file descriptors and the edge-triggered mode. Time complexity wise, internally epoll has O(log n) complexity, compared to poll O(n). The edge-triggered mode made the implementation tricky, the code must be able to handle cases of partially filled buffer, that is by checking 
    > errno == EAGAIN || errno == EWOULDBLOCK.

- ###### hopscotch hash table (hash_table.hpp)

    In the original guide, hash table is implemented using linked list with separate chaining collision resolution. This project opted for hopscotch algorithm, initially solely for the sake of it. But, upon further investigation, hopscotch should be faster due to more cache-friendly nature of the algorithm. Using template metaprogramming, current implementation provides two; owning and non-owning flavors. The owning version will copy the key and value, whereas the non-owning version only asks for the address of the key, which is suitable for intrusive data structures. Current implementation also provides strong no-exception guarantee on all operations in the non-owning flavor, provided table growth method is not prime-based (at least in current implementation state, and assuming table never grows beyond available memory). Finally, current implementation also saves hashed value of key in the bucket to help accelerate comparison.

- ###### red-black tree (rbtree.hpp)

    Self-balancing BST is paramount for a performant sorted-set (zset) implementation. In the original guide, AVL tree is used for implementation. This project opted for red-black tree for learning purposes. But other consideration is red-black tree should be faster for a modify-heavy use cases, compared to AVL tree which is faster for lookup use case. Current implementation is augmented (order-statistic), each node track the size of its subtree. This is pretty much required for a fast zset operations such as Zrank, Zquery (mimics Zrange), etc. Current implementation is non-owning, suitable for intrusive data structures use cases. The constructor only asks for a comparator. This design makes the implementation clean because the knowledge of offsets of the intrusive rbnodes and value comparison/ordering is contained within the user-provided comparator. The tree merely acts as a bookkeeping data structure. Current implementation provides no-throw guarantees on all operation if user-provided comparator is also nonthrowing.

- ###### priority queue (priority_queue.hpp)

    Priority queue is used for implementing timers. Functionally, there is no difference between original guide and this project. Current implementation provides 2 flavors; owning and non-owning. Owning variant will have (copy) the actual value as its interval value, whereas non-owning variant will have pointers as its internal value. Furthermore, made possible with template metaprogramming, some exotic functionalities such as index propagation to the original struct/class containing the intrusive node is restricted only to non-owning variant. Knowing which index the node currently is in the internal buffer is important because clients and entries can be deleted before their actual expiration time. This is also the reason why current implementation must provide a propagate up and down operation to maintain the invariant of a heap (in the case of timer it is min-heap). Current implementation's no-throw guarantee depends on whether value-type is nonthrowing when swapped and whether user-provided comparator is also nonthrowing.

- ###### custom memory pool (mempool.hpp)

    This project implemented an implicit-free custom memory pool, which uses a doubly-linked list to track free slots. The need for custom pool is to help reduce latency from calling system's allocator. Current implementation includes capabilities such as extending when full and recycling previous allocated pools. The worst-case complexity of constructing (including extending) the pool is O(n) for initializing the linked list, but insertion and recycling are O(1). In case of deletion, it can be amortized to O(1) if extending is infrequent, else the worst case is O(log(n)) due to the need of finding the address' original pool first before actual eviction. For destructing the pool, the worst-case complexity can be O(n) if the allocated type has a destructor, as opposed to types that has their destructor deleted, such as fundamental types, in which the worst-case complexity becomes O(1). Inside this project, this memory pool is used for allocating Entry types, znodes (Zset), and timer types.

- ###### lock-free threadpool

    This project implemented a threadpool which utilizes a lock-free MPMC (multi-producer multi-consumer) queue as its internal task queue. Main server thread submits client-serving jobs or memory-reclamation-jobs to the threadpool, and worker thread inside the pool consumes these jobs from the queue. Even worker threads can submit reclamation jobs to the queue, for instance when it serves a deletion client requests. This threadpool enables true parallelized client-serving (as opposed to concurrent serving, which is not necessarily be multithreaded) and asynchronous memory reclamation. This frees the main server thread to just doing connection management and jobs submission, further reducing latency. To accomodate this multithreading pattern, some objects are guarded with mutexes with just enough fine-grained locking to maximize parallelism and some objects are guarded with a reference counter to ensure safe memory reclamation.

#### Misc

C++ concepts/features used:
- std::string_view
- std::span
- exception
- reinterpret_cast
- std::unique_ptr
- signal handling
- std::optional
- constexpr
- concept
- template
- noexcept
- type traits
- constinit (past commit)
- std::unreachable
- placement new
- const_cast
- std::declval
- decltype
- adl
- SFINAE
- std::function (past commit)
- lambda expression
- functor
- static_assert
- std::move
- __builtin_alloca
- std::atomic
- memory ordering
- mutex

syscalls invoked:
- read()
- write()
- socket()
- connect()
- bind()
- listen()
- epoll()

#### License

MIT


[build-your-own]: https://build-your-own.org/redis/