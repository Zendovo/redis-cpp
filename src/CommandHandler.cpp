#include "../include/CommandHandler.hpp"
#include "../include/CommandRegistry.hpp"
#include "../include/RdbParser.hpp"
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fstream>

std::string CommandHandler::handleCommand(std::string &command, int client_fd)
{
    std::istringstream stream(command);
    RespValue value = Resp::parse(stream);
    Command cmd = Resp::parseCommand(value);

    // Handle PSYNC seperately
    if (cmd.name.compare("PSYNC") == 0)
    {
        std::cout << "Received PSYNC command from replica" << std::endl;

        // Send FULLRESYNC response
        CommandHandler *instance = CommandHandler::getInstance();
        std::string replid = instance->config.master_replid;
        std::string offset = std::to_string(instance->config.master_repl_offset);
        std::string fullResyncResponse = "+FULLRESYNC " + replid + " " + offset + "\r\n";
        send(client_fd, fullResyncResponse.c_str(), fullResyncResponse.size(), 0);

        // Send RDB file
        instance->sendRdbFile(client_fd);
        return "";
    }

    RespValue response = executeCommand(cmd.name, cmd.args);
    if (cmd.name.compare("SET") == 0) {
        // Propagate SET command to replicas
        CommandHandler *instance = CommandHandler::getInstance();
        instance->propagateCommandToReplicas(command);
    }
    std::string resp = Resp::buildRespString(response);
    std::cout << "Response: " << Resp::printEscapedString(resp) << std::endl;
    return resp;
}

void CommandHandler::propagateCommandToReplicas(std::string &command)
{
    std::lock_guard<std::mutex> lock(kv_mutex);
    for (int i = 0; i < 5; i++)
    {
        if (config.replica_ports[i] != 0)
        {
            int sock = socket(AF_INET, SOCK_STREAM, 0);
            if (sock < 0)
            {
                std::cerr << "Error creating socket" << std::endl;
                continue;
            }

            struct sockaddr_in server_address;
            server_address.sin_family = AF_INET;
            server_address.sin_port = htons(config.replica_ports[i]);

            if (inet_pton(AF_INET, "127.0.0.1", &server_address.sin_addr) <= 0)
            {
                std::cerr << "Invalid address or address not supported" << std::endl;
                close(sock);
                continue;
            }

            if (connect(sock, (struct sockaddr *)&server_address, sizeof(server_address)) < 0)
            {
                std::cerr << "Connection to replica failed" << std::endl;
                close(sock);
                continue;
            }

            std::cout << "Connected to replica at port " << config.replica_ports[i] << std::endl;
            send(sock, command.c_str(), command.size(), 0);
            close(sock);
        }
    }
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

void CommandHandler::saveToRdb(const std::string &rdbFilePath)
{
    std::lock_guard<std::mutex> lock(kv_mutex);

    std::ofstream file(rdbFilePath, std::ios::binary);
    if (!file.is_open()) {
        std::cerr << "Error opening RDB file for writing: " << rdbFilePath << std::endl;
        return;
    }

    // Write header
    file.write("REDIS", 5);
    file.write("0003", 4);

    unsigned char db_sel_marker = 0xFE;
    file.write(reinterpret_cast<const char*>(&db_sel_marker), 1);
    unsigned char db_sel = 0x00;
    file.write(reinterpret_cast<const char*>(&db_sel), 1);

    // Write key-value pairs
    for (const auto &pair : kv_store) {
        size_t key_len = pair.first.size();
        size_t value_len = pair.second.size();

        // exp
        if (kexp_store.find(pair.first.data()) != kexp_store.end()) {
            long exp = kexp_store.at(pair.first.data());

            unsigned char exp_marker = 0xFC;
            file.write(reinterpret_cast<const char*>(&exp_marker), 1);
            
            uint64_t exp_8byte = static_cast<uint64_t>(exp);
            file.write(reinterpret_cast<const char*>(&exp_8byte), sizeof(exp_8byte));
        }

        // type
        unsigned char value_type = 0x00;
        file.write(reinterpret_cast<const char*>(&value_type), 1);

        // key
        file.write(reinterpret_cast<const char *>(&key_len), 1);
        file.write(pair.first.data(), key_len);

        // value
        file.write(reinterpret_cast<const char *>(&value_len), 1);
        file.write(pair.second.data(), value_len);
    }

    unsigned char end_marker = 0xFF;
    file.write(reinterpret_cast<const char*>(&end_marker), 1);

    file.close();
}

void CommandHandler::saveToRdb()
{
    saveToRdb(config.dir + "/" + config.dbfilename);
}

void CommandHandler::sendRdbFile(int client_fd)
{
    std::ifstream rdbFile(config.dir + "/" + config.dbfilename, std::ios::binary | std::ios::ate);
    if (!rdbFile.is_open())
    {
        std::cerr << "Failed to open RDB file for sending\n";
        std::cout << "Sending empty RDB file\n";
        const unsigned char emptyRdbBinary[] = {
            0x52, 0x45, 0x44, 0x49, 0x53, 0x30, 0x30, 0x31, 0x31, 0xFA, 0x09, 0x72, 0x65, 0x64, 0x69, 0x73,
            0x2D, 0x76, 0x65, 0x72, 0x05, 0x37, 0x2E, 0x32, 0x2E, 0x30, 0xFA, 0x0A, 0x72, 0x65, 0x64, 0x69,
            0x73, 0x2D, 0x62, 0x69, 0x74, 0x73, 0xC0, 0x40, 0xFA, 0x05, 0x63, 0x74, 0x69, 0x6D, 0x65, 0xC2,
            0x6D, 0x08, 0xBC, 0x65, 0xFA, 0x08, 0x75, 0x73, 0x65, 0x64, 0x2D, 0x6D, 0x65, 0x6D, 0xC2, 0xB0,
            0xC4, 0x10, 0x00, 0xFA, 0x08, 0x61, 0x6F, 0x66, 0x2D, 0x62, 0x61, 0x73, 0x65, 0xC0, 0x00, 0xFF,
            0xF0, 0x6E, 0x3B, 0xFE, 0xC0, 0xFF, 0x5A, 0xA2
        };

        std::string header = "$" + std::to_string(sizeof(emptyRdbBinary)) + "\r\n";
        send(client_fd, header.c_str(), header.size(), 0);
        send(client_fd, emptyRdbBinary, sizeof(emptyRdbBinary), 0);
        return;
    }

    // Get the size of the file
    std::streamsize fileSize = rdbFile.tellg();
    rdbFile.seekg(0, std::ios::beg);

    // Send the file size in the required format
    std::string header = "$" + std::to_string(fileSize) + "\r\n";
    if (send(client_fd, header.c_str(), header.size(), 0) == -1)
    {
        std::cerr << "Failed to send RDB file size to client\n";
        rdbFile.close();
        return;
    }

    // Send the binary contents of the file
    char buffer[4096];
    while (rdbFile.read(buffer, sizeof(buffer)) || rdbFile.gcount() > 0)
    {
        ssize_t bytesSent = send(client_fd, buffer, rdbFile.gcount(), 0);
        if (bytesSent == -1)
        {
            std::cerr << "Failed to send RDB file to client\n";
            break;
        }
    }

    rdbFile.close();
    std::cout << "RDB file sent successfully\n";
}

void CommandHandler::receiveRdbFile()
{
    if (master_fd == -1)
    {
        std::cerr << "Master connection not established\n";
        return;
    }

    std::ofstream rdbFile(config.dir + "/" + config.dbfilename, std::ios::binary);
    if (!rdbFile.is_open())
    {
        std::cerr << "Failed to open RDB file for writing\n";
        return;
    }

    char buffer[4096];
    ssize_t bytesRead;
    std::cout << "Receiving RDB file from master...\n";
    bool headerReceived = false;
    std::string headerBuffer;

    while ((bytesRead = recv(master_fd, buffer, sizeof(buffer), 0)) > 0)
    {
        if (!headerReceived)
        {
            headerBuffer.append(buffer, bytesRead);
            size_t pos = headerBuffer.find("\r\n");
            if (pos != std::string::npos)
            {
                headerReceived = true;
                // Remove the header from the buffer
                headerBuffer.erase(0, pos + 2);
                rdbFile.write(headerBuffer.data(), headerBuffer.size());
            }
        }
        else
        {
            for (ssize_t i = 0; i < bytesRead; ++i)
            {
                if (static_cast<unsigned char>(buffer[i]) == 0xFF)
                {
                    rdbFile.write(buffer, i + 1);
                    std::cout << "End marker 0xFF received, stopping reception\n";
                    break;
                }
            }
            rdbFile.write(buffer, bytesRead);
        }
    }
    std::cout << "bytesRead:" << bytesRead << std::endl;

    if (bytesRead == -1)
    {
        std::cerr << "Error receiving RDB file from master\n";
    }
    else
    {
        std::cout << "RDB file received successfully\n";
    }

    rdbFile.close();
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

    master_fd = sock;

    char response[1024] = {0};
    int len;

    // PING
    std::string ping_command = "*1\r\n$4\r\nPING\r\n";
    len = sendCommandToSock(sock, ping_command, response);
    response[1024] = {0};

    // REPLCONF
    std::string replconf_cmd1 = "*3\r\n$8\r\nREPLCONF\r\n$14\r\nlistening-port\r\n$4\r\n" + std::to_string(config.port) + "\r\n";
    len = sendCommandToSock(sock, replconf_cmd1, response);
    response[1024] = {0};

    std::string replconf_cmd2 = "*3\r\n$8\r\nREPLCONF\r\n$4\r\ncapa\r\n$6\r\npsync2\r\n";
    len = sendCommandToSock(sock, replconf_cmd2, response);
    response[1024] = {0};

    // PSYNC
    std::string psync_cmd = "*3\r\n$5\r\nPSYNC\r\n$1\r\n?\r\n$2\r\n-1\r\n";
    len = sendCommandToSock(sock, psync_cmd, response);
    std::string fullresync(response);
    
    receiveRdbFile();

    // Close socket after receiving RDB file
    return 0;
}

int sendCommandToSock(int sock, std::string &command, char *response)
{
    std::cout << "Sending command to socket: " << Resp::printEscapedString(command) << std::endl;

    // Send the command
    if (send(sock, command.c_str(), command.size(), 0) == -1)
    {
        std::cerr << "Error sending command to socket" << std::endl;
        return -1;
    }

    // Wait for the response
    int totalBytesReceived = 0;
    while (true)
    {
        int len = recv(sock, response + totalBytesReceived, 1024 - totalBytesReceived - 1, 0);
        if (len > 0)
        {
            totalBytesReceived += len;
            response[totalBytesReceived] = '\0';

            // Check if the response is complete (ends with \r\n)
            if (totalBytesReceived >= 2 && response[totalBytesReceived - 2] == '\r' && response[totalBytesReceived - 1] == '\n')
            {
                std::cout << "Response from master: " << Resp::printEscapedString(std::string(response, totalBytesReceived)) << std::endl;
                break;
            }
        }
        else if (len == 0)
        {
            std::cerr << "Connection closed by peer" << std::endl;
            break;
        }
        else
        {
            std::cerr << "Error receiving response from socket" << std::endl;
            return -1;
        }
    }

    return totalBytesReceived;
}