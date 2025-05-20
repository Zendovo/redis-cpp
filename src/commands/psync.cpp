#include "../../include/CommandRegistry.hpp"
#include "../../include/Resp.hpp"
#include "../../include/CommandHandler.hpp"

RespValue psyncCommand(RespArray &args) {
    if (args.size() < 3) {
        return RespValue::error("ERR Wrong number of arguments for 'PSYNC' command");
    }

    CommandHandler *instance = CommandHandler::getInstance();
    std::string resp = "FULLRESYNC " + instance->config.master_replid + " " + std::to_string(instance->config.master_repl_offset);

    return RespValue::simpleString(resp);
}

REGISTER_COMMAND("PSYNC", psyncCommand);