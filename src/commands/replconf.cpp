#include "../../include/CommandRegistry.hpp"
#include "../../include/Resp.hpp"
#include "../../include/CommandHandler.hpp"

RespValue replconfCommand(RespArray &args) {
    if (args.size() < 3) {
        return RespValue::error("ERR Wrong number of arguments for 'REPLCONF' command");
    }
    
    // Store the replications in the CommandHandler instance
    CommandHandler *instance = CommandHandler::getInstance();

    if (args[1].type != RespValue::Type::BulkString || args[2].type != RespValue::Type::BulkString) {
        return RespValue::error("ERR value is not a string");
    }

    if (args[1].str == "listening-port") {
        // Check if port already exists
        for (int i = 0; i < instance->config.replica_count; i++) {
            if (instance->config.replica_ports[i] == std::stoi(args[2].str)) {
                return RespValue::simpleString("OK");
            }
        }

        // Just store the listening port for now
        instance->config.replica_count++;
        std::cout << args[2].str << std::endl;
        instance->config.replica_ports[instance->config.replica_count] = std::stoi(args[2].str);
    }


    return RespValue::simpleString("OK");
}

REGISTER_COMMAND("REPLCONF", replconfCommand);