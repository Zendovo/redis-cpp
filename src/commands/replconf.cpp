#include <strings.h>
#include "../../include/CommandRegistry.hpp"

RespValue replconfCommand(RespArray &args)
{
    if (args.size() < 3 || args.size() % 2 == 0)
        return RespValue::error("ERR wrong number of arguments for 'REPLCONF' command");

    for (size_t i = 1; i < args.size(); i += 2)
    {
        const char *option = args[i].str.c_str();
        if (strcasecmp(option, "listening-port") != 0 && strcasecmp(option, "capa") != 0)
            return RespValue::error("ERR unsupported REPLCONF option");
    }
    return RespValue::simpleString("OK");
}

REGISTER_COMMAND("REPLCONF", replconfCommand);
