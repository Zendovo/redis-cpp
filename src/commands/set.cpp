#include <chrono>
#include <strings.h>
#include "../../include/CommandRegistry.hpp"
#include "../../include/Resp.hpp"
#include "../../include/CommandHandler.hpp"

RespValue setCommand(RespArray &args) {
    if (args.size() < 3) {
        return RespValue::error("ERR Wrong number of arguments for 'SET' command");
    }

    if (args[1].type != RespValue::Type::BulkString) {
        return RespValue::error("ERR value is not a string");
    }

    CommandHandler *instance = CommandHandler::getInstance();

    if (args.size() == 5) {
        if (strcasecmp(args[3].str.c_str(), "PX") != 0) {
            return RespValue::error("ERR invalid command format");
        }
        try {
            instance->set(args[1].str, args[2].str, std::stoi(args[4].str));
        } catch (const std::invalid_argument &e) {
            return RespValue::error("ERR invalid expire time");
        } catch (const std::out_of_range &e) {
            return RespValue::error("ERR expire time out of range");
        }
    } else {
        instance->set(args[1].str, args[2].str);
    }

    return RespValue::simpleString("OK");
}

REGISTER_COMMAND("SET", setCommand);