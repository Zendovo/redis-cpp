#include "../include/CommandHandler.hpp"
#include "../include/CommandRegistry.hpp"
#include "../include/RdbParser.hpp"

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

void CommandHandler::loadFromRdb(const std::string &rdbFilePath)
{
    auto a = parseRdb(rdbFilePath);
    kv_store = a.first;
    kexp_store = a.second;
}

std::vector<std::string> CommandHandler::getAllKeys()
{
    std::lock_guard<std::mutex> lock(kv_mutex);
    std::vector<std::string> keys;
    for (const auto &pair : kv_store)
    {
        keys.push_back(pair.first);
    }
    return keys;
}

void CommandHandler::set(std::string &key, std::string &value, int expire_time)
{
    std::lock_guard<std::mutex> lock(kv_mutex);
    kv_store[key] = value;
    std::cout << "set_expire_time:" << expire_time << std::endl;
    if (expire_time > -1)
    {
        auto now = std::chrono::system_clock::now();
        long now_in_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        long expiration_time = now_in_ms + expire_time;
        kexp_store[key] = expiration_time;
    }
    else
    {
        kexp_store.erase(key);
    }
}

std::optional<std::string> CommandHandler::get(std::string &key)
{
    std::lock_guard<std::mutex> lock(kv_mutex);
    auto it = kv_store.find(key);
    if (it != kv_store.end())
    {
        auto exp_it = kexp_store.find(key);
        if (exp_it != kexp_store.end())
        {
            auto now = std::chrono::system_clock::now();
            long current_time = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
            if (current_time > exp_it->second)
            {
                kv_store.erase(key);
                kexp_store.erase(key);
                return std::nullopt;
            }
        }
        return it->second;
    }
    return std::nullopt;
}

void CommandHandler::del(std::string &key)
{
    std::lock_guard<std::mutex> lock(kv_mutex);
    kv_store.erase(key);
}