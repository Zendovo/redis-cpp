#include "../include/CommandHandler.hpp"
#include "../include/CommandRegistry.hpp"

std::unordered_map<std::string, std::string> kv_store;

std::string CommandHandler::handleCommand(std::string &command)
{
    std::istringstream stream(command);
    RespValue value = Resp::parse(stream);
    Command cmd = Resp::parseCommand(value);
    RespValue response = executeCommand(cmd.name, cmd.args);
    std::string resp = Resp::buildRespString(response);
    std::cout << "Response: " << Resp::printEscapedString(resp) << std::endl;
    return resp;
}

CommandRegistrar::CommandRegistrar(const std::string &name, std::function<RespValue(RespArray &)> func)
{
    CommandHandler *instance = CommandHandler::getInstance();
    instance->command_map[name] = func;
}

CommandHandler *CommandHandler::instance{nullptr};
std::mutex CommandHandler::mutex_;

CommandHandler *CommandHandler::getInstance()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (instance == nullptr)
    {
        instance = new CommandHandler();
    }
    return instance;
}

RespValue CommandHandler::executeCommand(std::string &command, RespArray &args)
{
    CommandHandler *instance = CommandHandler::getInstance();
    if (instance->command_map.find(command) == instance->command_map.end())
    {
        return RespValue::error("ERR unknown command '" + command + "'");
    }
    std::function<RespValue(RespArray &)> fn = instance->command_map[command];
    return fn(args);
}