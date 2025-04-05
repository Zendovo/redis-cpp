#include <chrono>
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
    
    CommandHandler *instance = CommandHandler::getInstance();
    std::optional<std::string> value = instance->get(args[1].str);
    if (!value.has_value()) {
        return RespValue::nullBulkString();
    }
    return RespValue::bulkString(value.value());
}

REGISTER_COMMAND("GET", getCommand);