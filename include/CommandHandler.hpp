#ifndef COMMAND_HANDLER_HPP
#define COMMAND_HANDLER_HPP

#include <iostream>
#include <string>
#include <unordered_map>
#include <functional>
#include <mutex>
#include "Resp.hpp"

extern std::unordered_map<std::string, std::string> kv_store;

class CommandHandler
{
public:
    static std::string handleCommand(std::string &command);
    static CommandHandler *getInstance();
    void operator=(const CommandHandler &) = delete;
    CommandHandler(const CommandHandler &) = delete;

    std::unordered_map<std::string, std::function<RespValue(RespArray &)>> command_map;

private:
    static CommandHandler *instance;
    static std::mutex mutex_;
    
    static RespValue executeCommand(std::string &command, RespArray &args);

protected:
    CommandHandler() {}
    ~CommandHandler() {}

};

#endif