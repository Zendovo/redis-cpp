#ifndef COMMAND_HANDLER_HPP
#define COMMAND_HANDLER_HPP

#include <iostream>
#include <string>
#include <unordered_map>
#include <functional>
#include <mutex>
#include <optional>
#include "Resp.hpp"
#include "Config.hpp"

class CommandHandler
{
public:
    static std::string handleCommand(std::string &command, int client_fd);
    static CommandHandler *getInstance();
    void operator=(const CommandHandler &) = delete;
    CommandHandler(const CommandHandler &) = delete;

    std::unordered_map<std::string, std::function<RespValue(RespArray &)>> command_map;
    RedisConfig config;

    void loadFromRdb(const std::string &rdbFilePath);
    void saveToRdb(const std::string &rdbFilePath);
    void saveToRdb();

    int master_fd = -1;
    int setup();
    int setupReplica(std::string &ip, int port);
    void sendRdbFile(int client_fd);
    void receiveRdbFile();

    std::vector<std::string> getAllKeys();
    void set(std::string &key, std::string &value, int expire_time = -1);
    std::optional<std::string> get(std::string &key);
    void del(std::string &key);

private:
    static CommandHandler *instance;
    static std::mutex mutex_;
    std::unordered_map<std::string, std::string> kv_store;
    std::unordered_map<std::string, long> kexp_store;
    std::mutex kv_mutex;
    
    static RespValue executeCommand(std::string &command, RespArray &args);
    void propagateCommandToReplicas(std::string &command);

protected:
    CommandHandler() {}
    ~CommandHandler() {}

};

int sendCommandToSock(int sock, std::string &command, char *response);

#endif