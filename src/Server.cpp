#include <iostream>
#include <unistd.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/epoll.h>
#include "../include/Server.hpp"
#include "../include/CommandHandler.hpp"

Server::Server(int fd)
{
  server_fd = fd;
  setNonBlocking(server_fd);
  epfd = epoll_create1(0);
  if (epfd == -1)
  {
    std::cerr << "epoll_create1 failed\n";
    exit(EXIT_FAILURE);
  }
  epoll_event event{};
  event.events = EPOLLIN;
  event.data.fd = server_fd;
  epoll_ctl(epfd, EPOLL_CTL_ADD, server_fd, &event);
}

void Server::startLoop()
{
  while (true)
  {
    int num_events = epoll_wait(epfd, events, MAX_EVENTS, -1);
    for (int i = 0; i < num_events; ++i)
    {
      int fd = events[i].data.fd;

      // Handle server socket
      if (fd == server_fd)
      {
        if (handleNewClient() == -1)
        {
          continue;
        }
        continue;
      }

      // Handle client input
      handleClientInput(fd);
    }
  }

  close(server_fd);
  close(epfd);
}

void Server::setNonBlocking(int fd)
{
  int flags = fcntl(fd, F_GETFL, 0);
  fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int Server::handleNewClient()
{
  sockaddr_in client_addr{};
  socklen_t client_len = sizeof(client_addr);
  int client_fd = accept(server_fd, (sockaddr *)&client_addr, &client_len);
  if (client_fd == -1)
    return -1;

  setNonBlocking(client_fd);
  epoll_event client_event{};
  client_event.events = EPOLLIN;
  client_event.data.fd = client_fd;
  epoll_ctl(epfd, EPOLL_CTL_ADD, client_fd, &client_event);

  std::cout << "New client: fd=" << client_fd << "\n";

  return 0;
}

int Server::handleClientInput(int client_fd)
{
  char buffer[512];
  ssize_t bytes = recv(client_fd, buffer, sizeof(buffer) - 1, 0);
  if (bytes < 0)
  {
    std::cerr << "recv failed for client fd=" << client_fd << "\n";
    close(client_fd);
    epoll_ctl(epfd, EPOLL_CTL_DEL, client_fd, nullptr);
    return -1;
  }
  else if (bytes == 0)
  {
    std::cout << "Client disconnected: fd=" << client_fd << "\n";
    close(client_fd);
    epoll_ctl(epfd, EPOLL_CTL_DEL, client_fd, nullptr);
    return 0;
  }

  buffer[bytes] = '\0';

  std::string command(buffer);
  std::cout << "Received command: " << Resp::printEscapedString(command) << std::endl;
  std::string response = CommandHandler::handleCommand(command, client_fd);

  if (send(client_fd, (const void *)response.c_str(), response.length(), 0) == -1)
  {
    std::cerr << "send failed for client fd=" << client_fd << "\n";
    close(client_fd);
    epoll_ctl(epfd, EPOLL_CTL_DEL, client_fd, nullptr);
    return -1;
  }

  return 0;
}