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
            std::string replicationInfo = "role:slave\r\n";
            replicationInfo += std::string("master_link_status:") +
                               (instance->config.masterLinkUp ? "up\r\n" : "down\r\n");
            replicationInfo += "master_replid:" + instance->config.master_replid + "\r\n";
            replicationInfo += "master_repl_offset:" + std::to_string(instance->config.master_repl_offset) + "\r\n";
            return RespValue::bulkString(replicationInfo);
        }
        
        std::string replicationInfo = "role:master\r\n";
        replicationInfo += "connected_slaves:" + std::to_string(instance->config.replica_count) + "\r\n";
        replicationInfo += "master_replid:" + instance->config.master_replid + "\r\n";
        replicationInfo += "master_repl_offset:" + std::to_string(instance->config.master_repl_offset) + "\r\n";
        return RespValue::bulkString(replicationInfo);
    }
    
    std::optional<std::string> value = instance->get(args[1].str);
    if (!value.has_value()) {
        return RespValue::nullBulkString();
    }
    return RespValue::bulkString(value.value());
}

REGISTER_COMMAND("INFO", infoCommand);