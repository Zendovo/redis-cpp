#ifndef COMMAND_REGISTRY_HPP
#define COMMAND_REGISTRY_HPP

#include <string>
#include <functional>
#include "Resp.hpp"

class CommandRegistrar
{
public:
    CommandRegistrar(const std::string &name, std::function<RespValue(RespArray &)> func);
};

#define REGISTER_COMMAND(name, fn) \
    static CommandRegistrar _registrar_##fn(name, fn);

#endif