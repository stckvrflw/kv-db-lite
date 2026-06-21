# kv-db-lite
Key-Value database lite (Redis-like) in idiomatic C++20.

C++ features used:
- string_view
- span
- exception
- reinterpret_cast

syscalls invoked:
- read()
- write()

socket api invoked:
- socket()
- connect()
- bind()
- listen()
- epoll()