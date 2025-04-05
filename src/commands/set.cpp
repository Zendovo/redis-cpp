#include "../../include/CommandRegistry.hpp"
#include "../../include/Resp.hpp"
#include "../../include/CommandHandler.hpp"

RespValue setCommand(RespArray &args) {
    if (args.size() < 3) {
        return RespValue::error("ERR Wrong number of arguments for 'SET' command");
    }

    if (args[1].type != RespValue::Type::BulkString) {
        return RespValue::error("ERR value is not a string");
    }

    kv_store[args[1].str] = args[2].str;
    return RespValue::simpleString("OK");
}

REGISTER_COMMAND("SET", setCommand);