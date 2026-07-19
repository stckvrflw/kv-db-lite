#pragma once

#include <exception>
#include <string>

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