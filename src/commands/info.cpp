#include "../../include/CommandRegistry.hpp"
#include "../../include/Resp.hpp"
#include "../../include/CommandHandler.hpp"

RespValue infoCommand(RespArray &args) {
    if (args.size() < 2) {
        return RespValue::error("ERR Wrong number of arguments for 'INFO' command");
    }

    if (args[1].type != RespValue::Type::BulkString) {
        return RespValue::error("ERR value is not a string");
    }

    CommandHandler *instance = CommandHandler::getInstance();
    if (args[1].str == "replication") {
        if (instance->config.isReplica) {
            return RespValue::bulkString("role:slave");
        }
        
        return RespValue::bulkString("role:master");
    }
    
    std::optional<std::string> value = instance->get(args[1].str);
    if (!value.has_value()) {
        return RespValue::nullBulkString();
    }
    return RespValue::bulkString(value.value());
}

REGISTER_COMMAND("INFO", infoCommand);