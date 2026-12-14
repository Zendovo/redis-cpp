#include <csignal>
#include <iostream>
#include <stdexcept>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#include "../include/Server.hpp"

namespace
{
volatile std::sig_atomic_t stopRequested = 0;

void handleExit(int)
{
    stopRequested = 1;
}
}

int main(int argc, char **argv)
{
    std::signal(SIGINT, handleExit);
    std::signal(SIGTERM, handleExit);

    try
    {
        auto &handler = *CommandHandler::getInstance();
        handler.config = parseConfig(argc, argv);

        int server_fd = socket(AF_INET, SOCK_STREAM, 0);
        if (server_fd < 0)
            throw std::runtime_error("Failed to create server socket");

        int reuse = 1;
        if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0)
            throw std::runtime_error("setsockopt failed");

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = INADDR_ANY;
        address.sin_port = htons(handler.config.port);
        if (bind(server_fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0)
            throw std::runtime_error("Failed to bind to port " + std::to_string(handler.config.port));
        handler.loadPersistence();
        if (listen(server_fd, SOMAXCONN) != 0)
            throw std::runtime_error("listen failed");

        Server server(server_fd);
        server.startLoop(stopRequested);
        handler.saveToRdb();
        close(server_fd);
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
