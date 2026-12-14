#include "../../include/CommandRegistry.hpp"

RespValue pingCommand(RespArray &args)
{
    if (args.size() == 1)
        return RespValue::simpleString("PONG");
    if (args.size() == 2)
        return RespValue::bulkString(args[1].str);
    return RespValue::error("ERR wrong number of arguments for 'PING' command");
}

REGISTER_COMMAND("PING", pingCommand);
