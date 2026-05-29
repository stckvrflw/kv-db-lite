#include <exception>
#include <string>

struct read_exception: std::exception
{
    explicit read_exception(char const *msg): msg_(msg) {}
    explicit read_exception(std::string const &msg): msg_(msg) {}

    char const *what() const noexcept
    {
        return msg_.c_str();
    }

    protected:
    std::string msg_;
};

struct write_exception: std::exception
{
    explicit write_exception(char const *msg): msg_(msg) {}
    explicit write_exception(std::string const &msg): msg_(msg) {}

    char const *what() const noexcept
    {
        return msg_.c_str();
    }

    protected:
    std::string msg_;
};