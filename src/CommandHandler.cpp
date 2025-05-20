#include "../include/CommandHandler.hpp"
#include "../include/CommandRegistry.hpp"
#include "../include/RdbParser.hpp"
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>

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

int CommandHandler::setup()
{
    if (config.isReplica) {
        std::string ip_port = config.replicaof;
        size_t colon_pos = ip_port.find(' ');
        if (colon_pos == std::string::npos)
        {
            std::cerr << "Invalid replicaof format. Expected <ip> <port>" << std::endl;
            return -1;
        }

        std::string ip = ip_port.substr(0, colon_pos);
        int port = std::stoi(ip_port.substr(colon_pos + 1));

        return setupReplica(ip, port);
    }

    config.master_replid = "8371b4fb1155b71f4a04d3e1bc3e18c4a990aeeb";
    return 0;
}

int CommandHandler::setupReplica(std::string &ip, int port)
{
    // Handshake with master
    std::cout << "Connecting to master at " << ip << ":" << port << std::endl;
    if (ip.compare("localhost") == 0) {
        ip = "127.0.0.1";
    }

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
    {
        std::cerr << "Error creating socket" << std::endl;
        return -1;
    }

    struct sockaddr_in server_address;
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(port);

    if (inet_pton(AF_INET, ip.c_str(), &server_address.sin_addr) <= 0)
    {
        std::cerr << "Invalid address or address not supported" << std::endl;
        close(sock);
        return -1;
    }

    if (connect(sock, (struct sockaddr *)&server_address, sizeof(server_address)) < 0)
    {
        std::cerr << "Connection to master failed" << std::endl;
        close(sock);
        return -1;
    }

    char response[1024] = {0};
    int len;

    // PING
    std::string ping_command = "*1\r\n$4\r\nPING\r\n";
    len = sendCommandToSock(sock, ping_command, response);
    std::cout << "Response from master: " << Resp::printEscapedString(std::string(response, len)) << std::endl;
    response[1024] = {0};

    // REPLCONF
    // std::string replconf_cmd1 = "*3\r\n$8\r\nREPLCONF\r\n$14\r\nlistening-port\r\n$4\r\n" + std::to_string(port) + "\r\n";
    // len = sendCommandToSock(sock, replconf_cmd1, response);
    // std::cout << "Response from master: " << std::string(response, len) << std::endl;
    // response[1024] = {0};

    // std::string replconf_cmd2 = "*3\r\n$8\r\nREPLCONF\r\n$4\r\ncapa\r\n$6\r\npsync2\r\n";
    // len = sendCommandToSock(sock, replconf_cmd2, response);
    // std::cout << "Response from master: " << std::string(response, len) << std::endl;
    // response[1024] = {0};

    // // PSYNC
    // std::string psync_cmd = "*3\r\n$5\r\nPSYNC\r\n$1\r\n?\r\n$2\r\n-1\r\n";
    // len = sendCommandToSock(sock, psync_cmd, response);
    // std::cout << "Response from master: " << std::string(response, len) << std::endl;
    // response[1024] = {0};

    close(sock);
    return 0;
}

int sendCommandToSock(int sock, std::string &command, char *response)
{
    std::cout << "Sending command to socket: " << Resp::printEscapedString(command) << std::endl;
    send(sock, command.c_str(), command.size(), 0);

    int len = recv(sock, response, sizeof(response) - 1, 0);
    if (len > 0)
    {
        std::cout << "Response from socket: " << std::string(response, len) << std::endl;
    }
    else
    {
        std::cerr << "Error receiving response from socket" << std::endl;
    }

    return len;
}