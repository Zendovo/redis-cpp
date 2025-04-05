#ifndef RESP_HPP
#define RESP_HPP

#include <string>
#include <iostream>
#include <sstream>
#include <variant>
#include <string>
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

    Command(const std::string &n, const RespArray &a) : name(n), args(a) {}
};

class Resp
{
public:
    static RespValue parse(std::istream &in);

    static Command parseCommand(RespValue &value);

    static std::string buildRespString(RespValue &value);

    static std::string printEscapedString(std::string);

private:
    static RespValue parseSimpleString(std::istream &in);

    static RespValue parseError(std::istream &in);

    static RespValue parseInteger(std::istream &in);

    static RespValue parseBulkString(std::istream &in);

    static RespValue parseArray(std::istream &in);
};

#endif // RESP_HPP