#include "../../include/CommandRegistry.hpp"
#include "../../include/Resp.hpp"
#include "../../include/CommandHandler.hpp"

RespValue getCommand(RespArray &args) {
    if (args.size() < 2) {
        return RespValue::error("ERR Wrong number of arguments for 'GET' command");
    }
    if (args[1].type != RespValue::Type::BulkString) {
        return RespValue::error("ERR value is not a string");
    }
    if (kv_store.find(args[1].str) == kv_store.end()) {
        return RespValue::nullBulkString();
    }
    return RespValue::bulkString(kv_store[args[1].str]);
}

REGISTER_COMMAND("GET", getCommand);