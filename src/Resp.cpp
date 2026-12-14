#include "../include/Resp.hpp"

#include <cctype>
#include <charconv>
#include <stdexcept>

bool Resp::parseInteger(std::string_view text, int64_t &number)
{
    if (text.empty())
        return false;
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end;
}

static std::optional<int64_t> readLength(std::string_view buffer, size_t &pos, char prefix)
{
    if (pos == buffer.size())
        return std::nullopt;
    if (buffer[pos] != prefix)
        throw std::runtime_error("Invalid RESP prefix");

    size_t end = buffer.find("\r\n", pos + 1);
    if (end == std::string_view::npos)
        return std::nullopt;

    int64_t length;
    if (!Resp::parseInteger(buffer.substr(pos + 1, end - pos - 1), length) || length < 0)
        throw std::runtime_error("Invalid RESP length");
    pos = end + 2;
    return length;
}

std::optional<Command> Resp::parseCommand(std::string_view buffer, size_t &consumed)
{
    size_t pos = 0;
    auto count = readLength(buffer, pos, '*');
    if (!count)
        return std::nullopt;
    if (*count == 0)
        throw std::runtime_error("Empty command");

    Command command;
    for (int64_t i = 0; i < *count; ++i)
    {
        auto length = readLength(buffer, pos, '$');
        if (!length || static_cast<uint64_t>(*length) > buffer.size() - pos ||
            buffer.size() - pos - *length < 2)
            return std::nullopt;

        if (buffer.substr(pos + *length, 2) != "\r\n")
            throw std::runtime_error("Invalid RESP bulk string");
        command.args.push_back(RespValue::bulkString(std::string(buffer.substr(pos, *length))));
        pos += *length + 2;
    }

    command.name = command.args.front().str;
    for (char &ch : command.name)
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    consumed = pos;
    return command;
}

std::string Resp::encodeCommand(std::initializer_list<std::string_view> args)
{
    std::string result = "*" + std::to_string(args.size()) + "\r\n";
    for (auto arg : args)
    {
        result += "$" + std::to_string(arg.size()) + "\r\n";
        result.append(arg);
        result += "\r\n";
    }
    return result;
}

std::string Resp::buildRespString(const RespValue &value)
{
    switch (value.type)
    {
    case RespValue::Type::SimpleString:
        return "+" + value.str + "\r\n";
    case RespValue::Type::Error:
        return "-" + value.str + "\r\n";
    case RespValue::Type::Integer:
        return ":" + std::to_string(value.integer) + "\r\n";
    case RespValue::Type::BulkString:
        return "$" + std::to_string(value.str.size()) + "\r\n" + value.str + "\r\n";
    case RespValue::Type::NullBulkString:
        return "$-1\r\n";
    case RespValue::Type::Array:
        std::string result = "*" + std::to_string(value.array.size()) + "\r\n";
        for (const auto &item : value.array)
            result += buildRespString(item);
        return result;
    }
    throw std::runtime_error("Invalid RESP type");
}
