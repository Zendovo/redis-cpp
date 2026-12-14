#include "../include/CommandHandler.hpp"
#include "../include/CommandRegistry.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

CommandRegistrar::CommandRegistrar(const std::string &name, std::function<RespValue(RespArray &)> func)
{
    CommandHandler::getInstance()->command_map[name] = std::move(func);
}

CommandHandler *CommandHandler::getInstance()
{
    static CommandHandler instance;
    return &instance;
}

RespValue CommandHandler::executeCommand(Command &command)
{
    auto handler = command_map.find(command.name);
    if (handler == command_map.end())
        return RespValue::error("ERR unknown command '" + command.name + "'");
    return handler->second(command.args);
}

std::string CommandHandler::snapshot() const
{
    std::ostringstream output;
    writeRdb(output, data);
    return output.str();
}

void CommandHandler::loadSnapshot(const std::string &bytes)
{
    std::istringstream input(bytes);
    RdbData snapshot;
    if (!bytes.empty())
        snapshot = readRdb(input);
    if (config.appendonly)
        replaceAof(snapshot);
    data = std::move(snapshot);
}

void CommandHandler::saveToRdb()
{
    if (config.dbfilename.empty())
        return;
    std::string path = config.dir + "/" + config.dbfilename;
    if (config.appendonly && std::filesystem::exists(path) && std::filesystem::equivalent(path, aofPath))
        throw std::runtime_error("RDB and AOF must use different files");

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    writeRdb(file, data);
    file.close();
    if (!file)
        throw std::runtime_error("Failed to save RDB file");
}

std::vector<std::string> CommandHandler::getAllKeys() const
{
    std::vector<std::string> keys;
    auto now = nowInMilliseconds();
    for (const auto &[key, value] : data.values)
    {
        auto expiry = data.expirations.find(key);
        if (expiry == data.expirations.end() || expiry->second > now)
            keys.push_back(key);
    }
    return keys;
}

void CommandHandler::applySet(const std::string &key, const std::string &value,
                              std::optional<int64_t> expiration)
{
    data.values[key] = value;
    if (expiration)
        data.expirations[key] = *expiration;
    else
        data.expirations.erase(key);
}

std::optional<std::string> CommandHandler::get(const std::string &key)
{
    auto it = data.values.find(key);
    if (it == data.values.end())
        return std::nullopt;

    auto expiry = data.expirations.find(key);
    if (expiry != data.expirations.end() && expiry->second <= nowInMilliseconds())
    {
        data.values.erase(it);
        data.expirations.erase(expiry);
        return std::nullopt;
    }
    return it->second;
}
