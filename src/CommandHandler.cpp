#include "../include/CommandHandler.hpp"

std::string CommandHandler::handleCommand(std::string &command)
{
    std::istringstream stream(command);
    RespValue value = Resp::parse(stream);
    Command cmd = Resp::parseCommand(value);
    RespValue response = executeCommand(cmd.name, cmd.args);
    std::string resp = Resp::buildRespString(response);
    std::cout << "Response: " << Resp::printEscapedString(command) << std::endl;
    return resp;
}

RespValue CommandHandler::executeCommand(std::string &command, RespArray &args)
{
    if (command == "PING")
    {
        return ping();
    }
    else if (command == "ECHO")
    {
        return echo(args.empty() ? "" : args[1].str);
    }
    else
    {
        return RespValue{RespValue::Type::Error, "Invalid Command", 0, {}};
    }
}

RespValue CommandHandler::ping() {
    return {RespValue{RespValue::Type::BulkString, "PONG", 0, {}}};
}

RespValue CommandHandler::echo(const std::string &message) {
    return RespValue{RespValue::Type::BulkString, message, 0, {}};
}