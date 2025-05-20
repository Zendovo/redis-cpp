#include <iostream>
#include <cstdlib>
#include <string>
#include <cstring>
#include <csignal>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <sys/epoll.h>
#include "../include/Server.hpp"
#include "../include/Config.hpp"
#include "../include/CommandHandler.hpp"

void handleExit(int signal);

int main(int argc, char **argv)
{
  // Flush after every std::cout / std::cerr
  std::cout << std::unitbuf;
  std::cerr << std::unitbuf;

  std::signal(SIGINT, handleExit);
  std::signal(SIGTERM, handleExit);

  int server_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (server_fd < 0)
  {
    std::cerr << "Failed to create server socket\n";
    return 1;
  }

  // Since the tester restarts your program quite often, setting SO_REUSEADDR
  // ensures that we don't run into 'Address already in use' errors
  int reuse = 1;
  if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0)
  {
    std::cerr << "setsockopt failed\n";
    return 1;
  }

  RedisConfig cfg = parseConfig(argc, argv);

  struct sockaddr_in server_addr;
  server_addr.sin_family = AF_INET;
  server_addr.sin_addr.s_addr = INADDR_ANY;
  server_addr.sin_port = htons(cfg.port);

  if (bind(server_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) != 0)
  {
    std::cerr << "Failed to bind to port " << cfg.port << "\n";
    return 1;
  }

  int connection_backlog = 5;
  if (listen(server_fd, connection_backlog) != 0)
  {
    std::cerr << "listen failed\n";
    return 1;
  }

  struct sockaddr_in client_addr;
  int client_addr_len = sizeof(client_addr);
  std::cout << "Waiting for a client to connect...\n";

  CommandHandler *instance = CommandHandler::getInstance();
  instance->config = cfg;
  instance->setup();

  if (!cfg.dbfilename.empty()) instance->loadFromRdb(cfg.dir + "/" + cfg.dbfilename);

  Server server(server_fd);
  server.startLoop();

  return 0;
}

void handleExit(int signal)
{
  std::cout << "Saving data to RDB file before exiting..." << std::endl;
  CommandHandler::getInstance()->saveToRdb();
  exit(signal);
}