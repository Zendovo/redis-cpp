#include "../include/Resp.hpp"

RespValue Resp::parse(std::istream &in)
{
    char prefix;
    in.get(prefix);

    switch (prefix)
    {
    case '+':
        return parseSimpleString(in);
    case '-':
        return parseError(in);
    case ':':
        return parseInteger(in);
    case '$':
        return parseBulkString(in);
    case '*':
        return parseArray(in);
    default:
        throw std::runtime_error("Invalid RESP prefix");
    }
}

Command Resp::parseCommand(RespValue &value)
{
    if (value.type != RespValue::Type::Array && value.type != RespValue::Type::BulkString || value.array.empty())
    {
        throw std::runtime_error("Expected an array for command");
    }

    if (value.type == RespValue::Type::BulkString)
    {
        return Command(value.str, RespArray{});
    }

    RespArray args = value.array;
    if (args.empty())
    {
        throw std::runtime_error("Empty command");
    }

    std::string command_name = args[0].str;
    return Command(command_name, args);
}

std::string Resp::buildRespString(RespValue &value)
{
    std::ostringstream oss;

    switch (value.type)
    {
    case RespValue::Type::SimpleString:
        oss << "+" << value.str << "\r\n";
        break;
    case RespValue::Type::Error:
        oss << "-" << value.str << "\r\n";
        break;
    case RespValue::Type::Integer:
        oss << ":" << value.integer << "\r\n";
        break;
    case RespValue::Type::BulkString:
        oss << "$" << value.str.size() << "\r\n"
            << value.str << "\r\n";
        break;
    case RespValue::Type::NullBulkString:
        oss << "$-1\r\n";
        break;
    case RespValue::Type::Array:
        oss << "*" << value.array.size() << "\r\n";
        for (auto &item : value.array)
        {
            oss << buildRespString(item);
        }
        break;
    }

    return oss.str();
}

RespValue Resp::parseSimpleString(std::istream &in)
{
    std::string str;
    std::getline(in, str);
    return RespValue::simpleString(str);
}

RespValue Resp::parseError(std::istream &in)
{
    std::string str;
    std::getline(in, str);
    return RespValue::error(str);
}

RespValue Resp::parseInteger(std::istream &in)
{
    std::string str;
    std::getline(in, str);
    return RespValue::integer_f(std::stoll(str));
}

RespValue Resp::parseBulkString(std::istream &in)
{
    std::string length_str;
    std::getline(in, length_str);
    size_t length = std::stoul(length_str);

    std::string str(length, '\0');
    in.read(&str[0], length);
    in.ignore(2); // Ignore CRLF

    return RespValue::bulkString(str);
}

RespValue Resp::parseArray(std::istream &in)
{
    std::string length_str;
    std::getline(in, length_str);
    size_t length = std::stoul(length_str);

    RespArray arr;
    for (size_t i = 0; i < length; ++i)
    {
        arr.push_back(parse(in));
    }

    return RespValue::array_f(arr);
}

std::string Resp::printEscapedString(std::string str)
{
  std::ostringstream escapedResp;
  for (char c : str)
  {
    switch (c)
    {
    case '\n':
      escapedResp << "\\n";
      break;
    case '\r':
      escapedResp << "\\r";
      break;
    case '\t':
      escapedResp << "\\t";
      break;
    case '\\':
      escapedResp << "\\\\";
      break;
    case '\"':
      escapedResp << "\\\"";
      break;
    default:
      escapedResp << c;
      break;
    }
  }
  return escapedResp.str();
}
