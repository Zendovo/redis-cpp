#ifndef SERVER_HPP
#define SERVER_HPP

#include <sys/epoll.h>

#define MAX_EVENTS 64

class Server
{
public:
  explicit Server(int fd);
  void startLoop();
  static void setNonBlocking(int fd);

private:
  int epfd;
  int server_fd;
  epoll_event events[MAX_EVENTS];

  int handleNewClient();
  int handleClientInput(int client_fd);
};

#endif // SERVER_HPP
