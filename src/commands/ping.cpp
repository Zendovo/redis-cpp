#include "../../include/CommandRegistry.hpp"
#include "../../include/Resp.hpp"

RespValue pingCommand(RespArray &args) {
    return RespValue::bulkString("PONG");
}

REGISTER_COMMAND("PING", pingCommand);