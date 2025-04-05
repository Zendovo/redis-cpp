#include <chrono>
#include "../../include/CommandRegistry.hpp"
#include "../../include/Resp.hpp"
#include "../../include/CommandHandler.hpp"

RespValue keysCommand(RespArray &args) {
    if (args.size() < 2) {
        return RespValue::error("ERR Wrong number of arguments for 'GET' command");
    }

    if (args[1].type != RespValue::Type::BulkString) {
        return RespValue::error("ERR value is not a string");
    }

    if (args[1].str == "*") {
        CommandHandler *instance = CommandHandler::getInstance();
        RespArray result;
        for (auto key : instance->getAllKeys()) {
            result.push_back(RespValue::bulkString(key));
        }
        return RespValue::array_f(result);
    }
    return RespValue::array_f({});
}

REGISTER_COMMAND("KEYS", keysCommand);