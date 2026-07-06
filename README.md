# kv-db-lite
Key-Value database lite (Redis-like) in idiomatic C++20.

C++ features used:
- string_view
- span
- exception
- reinterpret_cast
- unique_ptr
- signal handling
- optional
- constexpr
- concept

syscalls invoked:
- read()
- write()

socket api invoked:
- socket()
- connect()
- bind()
- listen()
- epoll()