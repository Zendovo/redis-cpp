#ifndef COMMAND_HANDLER_HPP
#define COMMAND_HANDLER_HPP

#include <iostream>
#include <string>
#include "Resp.hpp"

class CommandHandler
{
public:
    static std::string handleCommand(std::string &command);

private:
    static RespValue executeCommand(std::string &command, RespArray &args);
    static RespValue ping();
    static RespValue echo(const std::string &message);
};

#endif