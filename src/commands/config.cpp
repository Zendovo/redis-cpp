#include "../../include/CommandRegistry.hpp"
#include "../../include/Resp.hpp"
#include "../../include/CommandHandler.hpp"

RespValue configCommand(RespArray &args) {
    if (args.size() < 3) {
        return RespValue::error("ERR Wrong number of arguments for 'CONFIG' command");
    }

    if (args[1].type != RespValue::Type::BulkString) {
        return RespValue::error("ERR value is not a string");
    }

    if (args[1].str.compare("GET") == 0) {
        if (args[2].type != RespValue::Type::BulkString) {
            return RespValue::error("ERR value is not a string");
        }
        CommandHandler *instance = CommandHandler::getInstance();
        if (args[2].str == "dir") {
            return RespValue::array_f({RespValue::bulkString("dir"), RespValue::bulkString(instance->config.dir)});
        } else if (args[2].str == "dbfilename") {
            return RespValue::array_f({RespValue::bulkString("dbfilename"), RespValue::bulkString(instance->config.dbfilename)});
        } else {
            return RespValue::error("ERR unknown configuration parameter");
        }
    } else if (args[1].str.compare("SET") == 0) {
        if (args.size() != 4) {
            return RespValue::error("ERR Wrong number of arguments for 'CONFIG SET' command");
        }
        if (args[2].type != RespValue::Type::BulkString || args[3].type != RespValue::Type::BulkString) {
            return RespValue::error("ERR value is not a string");
        }
        CommandHandler *instance = CommandHandler::getInstance();
        if (args[2].str == "dir") {
            instance->config.dir = args[3].str;
            return RespValue::simpleString("OK");
        } else if (args[2].str == "verbose") {
            instance->config.dbfilename = args[3].str;
            return RespValue::simpleString("OK");
        } else {
            return RespValue::error("ERR unknown configuration parameter");
        }
    } else {
        return RespValue::error("ERR unknown CONFIG command");
    }
}

REGISTER_COMMAND("CONFIG", configCommand);