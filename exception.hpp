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

#include <exception>
#include <string>

namespace kvdblite
{

struct read_exception: std::exception
{
    explicit read_exception(char const *msg){msg_+=msg;}
    explicit read_exception(std::string const &msg){msg_+=msg;}

    char const *what() const noexcept
    {
        return msg_.c_str();
    }

    protected:
    std::string msg_ = "Read Exception. ";
};

struct write_exception: std::exception
{
    explicit write_exception(char const *msg) {msg_+=msg;}
    explicit write_exception(std::string const &msg) {msg_+=msg;}

    char const *what() const noexcept
    {
        return msg_.c_str();
    }

    protected:
    std::string msg_ = "Write Exception. ";
};

struct oversize_exception: std::exception
{
    explicit oversize_exception(char const *msg) {msg_+=msg;}
    explicit oversize_exception(std::string const &msg) {msg_+=msg;}

    char const *what() const noexcept
    {
        return msg_.c_str();
    }

    protected:
    std::string msg_ = "Oversize Exception. ";
};

struct hash_table_full_exception: std::exception
{
    explicit hash_table_full_exception(char const *msg) {msg_+=msg;}
    explicit hash_table_full_exception(std::string const &msg) {msg_+=msg;}

    char const *what() const noexcept
    {
        return msg_.c_str();
    }

    protected:
    std::string msg_ = "Hash table Exception: ";
};

}