#include "../../include/CommandRegistry.hpp"
#include "../../include/Resp.hpp"

RespValue echoCommand(RespArray &args) {
    if (args.size() < 2) {
        return RespValue::error("ERR wrong number of arguments for 'echo' command");
    }
    return RespValue::bulkString(args[1].str);
}

REGISTER_COMMAND("ECHO", echoCommand);