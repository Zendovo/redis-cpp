#include <limits>
#include <strings.h>
#include "../../include/CommandHandler.hpp"

RespValue parseSet(const RespArray &args, SetOperation &operation)
{
    if (args.size() != 3 && args.size() != 5)
        return RespValue::error("ERR wrong number of arguments for 'SET' command");

    std::optional<int64_t> expiration;
    if (args.size() == 5)
    {
        int64_t time;
        auto now = nowInMilliseconds();
        if (!Resp::parseInteger(args[4].str, time) || time <= 0)
            return RespValue::error("ERR invalid expire time");
        if (strcasecmp(args[3].str.c_str(), "PX") == 0 && time <= std::numeric_limits<int64_t>::max() - now)
            expiration = now + time;
        else if (strcasecmp(args[3].str.c_str(), "PXAT") == 0)
            expiration = time;
        else
            return RespValue::error("ERR invalid expiration option or out-of-range time");
    }

    operation = {args[1].str, args[2].str, expiration};
    return RespValue::simpleString("OK");
}

std::string SetOperation::encode() const
{
    if (expiration)
        return Resp::encodeCommand({"SET", key, value, "PXAT", std::to_string(*expiration)});
    return Resp::encodeCommand({"SET", key, value});
}
