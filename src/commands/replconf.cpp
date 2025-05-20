#include "../../include/CommandRegistry.hpp"
#include "../../include/Resp.hpp"
#include "../../include/CommandHandler.hpp"

RespValue replconfCommand(RespArray &args) {
    if (args.size() < 3) {
        return RespValue::error("ERR Wrong number of arguments for 'REPLCONF' command");
    }

    return RespValue::simpleString("OK");
}

REGISTER_COMMAND("REPLCONF", replconfCommand);