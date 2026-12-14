#ifndef COMMAND_HANDLER_HPP
#define COMMAND_HANDLER_HPP

#include <functional>
#include <string>
#include <unordered_map>

#include "Config.hpp"
#include "RdbParser.hpp"
#include "Resp.hpp"

struct SetOperation
{
    std::string key;
    std::string value;
    std::optional<int64_t> expiration;

    std::string encode() const;
};

RespValue parseSet(const RespArray &args, SetOperation &operation);

class CommandHandler
{
public:
    static CommandHandler *getInstance();
    CommandHandler(const CommandHandler &) = delete;
    void operator=(const CommandHandler &) = delete;

    std::unordered_map<std::string, std::function<RespValue(RespArray &)>> command_map;
    RedisConfig config;

    void loadPersistence();
    void saveToRdb();
    std::string snapshot() const;
    void loadSnapshot(const std::string &bytes);

    RespValue executeCommand(Command &command);
    std::vector<std::string> getAllKeys() const;
    bool appendAof(std::string_view records);
    void applySet(const std::string &key, const std::string &value, std::optional<int64_t> expiration);
    std::optional<std::string> get(const std::string &key);

private:
    CommandHandler() = default;
    ~CommandHandler();

    RdbData data;
    std::string aofPath;
    int aofFd = -1;
    bool aofFailed = false;

    void replaceAof(const RdbData &snapshot);
    void replayAof();
};

#endif
