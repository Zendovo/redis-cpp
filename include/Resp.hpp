#ifndef RESP_HPP
#define RESP_HPP

#include <string>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <vector>

struct RespValue;

using RespArray = std::vector<RespValue>;

struct RespValue
{
    enum class Type
    {
        SimpleString,
        Error,
        Integer,
        BulkString,
        NullBulkString,
        Array
    };
    Type type;

    std::string str; // For SimpleString, Error, BulkString
    int64_t integer; // For Integer
    RespArray array; // For Array

    static RespValue simpleString(const std::string &s)
    {
        return {Type::SimpleString, s, 0, {}};
    }

    static RespValue error(const std::string &s)
    {
        return {Type::Error, s, 0, {}};
    }

    static RespValue integer_f(int64_t i)
    {
        return {Type::Integer, "", i, {}};
    }

    static RespValue bulkString(const std::string &s)
    {
        return {Type::BulkString, s, 0, {}};
    }

    static RespValue nullBulkString()
    {
        return {Type::NullBulkString, "", 0, {}};
    }

    static RespValue array_f(const RespArray &arr)
    {
        return {Type::Array, "", 0, arr};
    }
};

struct Command
{
    std::string name;
    RespArray args;

};

class Resp
{
public:
    // A missing result means the buffer ends in an incomplete command.
    static std::optional<Command> parseCommand(std::string_view buffer, size_t &consumed);
    static std::string encodeCommand(std::initializer_list<std::string_view> args);
    static bool parseInteger(std::string_view text, int64_t &number);
    static std::string buildRespString(const RespValue &value);
};

#endif
