#include "../include/Server.hpp"

#include <cerrno>
#include <iostream>
#include <random>
#include <stdexcept>
#include <system_error>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>

namespace
{
void setNonBlocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        throw std::runtime_error("Failed to make socket nonblocking");
}

}

Server::Server(int fd) : server_fd(fd)
{
    setNonBlocking(server_fd);
    epfd = epoll_create1(EPOLL_CLOEXEC);
    if (epfd < 0)
        throw std::runtime_error("epoll_create1 failed");

    epoll_event event{};
    event.events = EPOLLIN;
    event.data.fd = server_fd;
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, server_fd, &event) < 0)
        throw std::runtime_error("Failed to register listening socket");

    if (handler.config.isReplica)
        resolveMaster();
    else
    {
        std::random_device random;
        constexpr char hex[] = "0123456789abcdef";
        for (int i = 0; i < 40; ++i)
            handler.config.master_replid += hex[random() % 16];
    }
}

void Server::addConnection(int fd, bool connecting)
{
    setNonBlocking(fd);

    // SET's +OK and the later WAIT reply can be flushed on separate epoll turns.
    // Nagle can hold the second small write until the peer's delayed TCP ACK arrives.
    // Use TCP_NODELAY on both accepted sockets and outbound replica connections so
    // client replies and replication control frames can be sent as soon as they are ready.
    const int enabled = 1;
    if (setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &enabled, sizeof(enabled)) < 0)
        throw std::system_error(errno, std::generic_category(), "Failed to set TCP_NODELAY");

    epoll_event event{};
    event.events = EPOLLIN | EPOLLRDHUP;
    if (connecting)
        event.events |= EPOLLOUT;
    event.data.fd = fd;
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &event) < 0)
        throw std::runtime_error("Failed to register connection");
    connections.try_emplace(fd);
}

void Server::acceptClient()
{
    int fd = accept(server_fd, nullptr, nullptr);
    if (fd >= 0)
        addConnection(fd);
}

void Server::closeConnection(int fd)
{
    // Commands already read from a closing socket still belong to this batch.
    commitWrites();
    epoll_ctl(epfd, EPOLL_CTL_DEL, fd, nullptr);
    close(fd);
    connections.erase(fd);
    replicaAcks.erase(fd);
    handler.config.replica_count = replicaAcks.size();
    if (fd == master_fd)
    {
        handler.config.masterLinkUp = false;
        upstreamWriteFailed = false;
        master_fd = -1;
        // Retry from the last applied offset. Any incomplete frame dies with the old socket.
        upstreamDeadline = Clock::now() + std::chrono::milliseconds(200);
    }
}

void Server::updateInterest(int fd, bool writable)
{
    epoll_event event{};
    event.events = EPOLLIN | EPOLLRDHUP;
    if (writable)
        event.events |= EPOLLOUT;
    event.data.fd = fd;
    if (epoll_ctl(epfd, EPOLL_CTL_MOD, fd, &event) < 0)
        throw std::runtime_error("Failed to update connection events");
}

void Server::queueOutput(int fd, std::string_view bytes)
{
    auto &connection = connections.at(fd);
    if (connection.output.empty())
        updateInterest(fd, true);
    connection.output.append(bytes);
}

bool Server::flushOutput(int fd)
{
    auto &connection = connections.at(fd);
    while (connection.sent < connection.output.size())
    {
        // Keep batching frames already queued together even with TCP_NODELAY enabled.
        auto count = send(fd, connection.output.data() + connection.sent,
                          connection.output.size() - connection.sent, MSG_NOSIGNAL);
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        {
            if (connection.sent >= connection.output.size() - connection.sent)
            {
                connection.output.erase(0, connection.sent);
                connection.sent = 0;
            }
            return true;
        }
        if (count <= 0)
            return false;
        connection.sent += count;
    }
    connection.output.clear();
    connection.sent = 0;
    updateInterest(fd, false);
    return true;
}

bool Server::readInput(int fd)
{
    char buffer[65536];
    ssize_t bytes = recv(fd, buffer, sizeof(buffer), 0);
    if (bytes <= 0)
        return bytes < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK);

    connections.at(fd).input.append(buffer, bytes);
    if (fd == master_fd && upstreamPhase != UpstreamPhase::Streaming)
    {
        readUpstreamHandshake();
        if (upstreamPhase != UpstreamPhase::Streaming)
            return true;
    }
    processInput(fd);
    return true;
}

void Server::processInput(int fd)
{
    auto &connection = connections.at(fd);
    size_t cursor = 0;
    while (!connection.wait && cursor < connection.input.size())
    {
        size_t bytes = 0;
        std::string_view input = std::string_view(connection.input).substr(cursor);
        // Replication peers can send newline keepalives outside the RESP stream.
        if (input.front() == '\n' && (fd == master_fd || replicaAcks.contains(fd)))
        {
            ++cursor;
            continue;
        }

        std::optional<Command> command;
        try
        {
            command = Resp::parseCommand(input, bytes);
        }
        catch (const std::runtime_error &)
        {
            if (fd == master_fd || replicaAcks.contains(fd))
                throw;
            commitWrites();
            queueOutput(fd, "-ERR invalid RESP command\r\n");
            connection.input.clear();
            return;
        }

        if (!command)
            break;

        if (command->name == "SET" && (fd == master_fd ||
            (!handler.config.isReplica && !replicaAcks.contains(fd))))
        {
            handleSet(fd, *command, input.substr(0, bytes));
        }
        else
        {
            // Reads, WAIT, and PSYNC must observe the preceding durable writes.
            commitWrites();
            if (fd == master_fd && !upstreamWriteFailed)
                applyReplication(*command, bytes);
            else if (fd != master_fd)
                handleCommand(fd, *command);
        }
        cursor += bytes;
        if (fd == master_fd && upstreamWriteFailed)
            break;
    }
    connection.input.erase(0, cursor);
}

void Server::handleCommand(int fd, Command &command)
{
    const auto &args = command.args;
    if (replicaAcks.contains(fd))
    {
        recordReplicaAck(fd, command);
        return;
    }

    if (command.name == "PSYNC" && !handler.config.isReplica && args.size() == 3)
    {
        syncReplica(fd, args);
        return;
    }

    if (command.name == "WAIT")
    {
        handleWait(fd, args);
        return;
    }

    if (command.name == "SET" && handler.config.isReplica)
    {
        queueOutput(fd, "-READONLY You can't write against a read only replica.\r\n");
        return;
    }
    if (handler.config.isReplica && handler.config.master_replid.empty() &&
        (command.name == "GET" || command.name == "KEYS"))
    {
        queueOutput(fd, "-LOADING Replica is waiting for its first synchronization.\r\n");
        return;
    }

    queueOutput(fd, Resp::buildRespString(handler.executeCommand(command)));
}

void Server::handleSet(int fd, const Command &command, std::string_view frame)
{
    SetOperation operation;
    auto response = parseSet(command.args, operation);
    if (response.type == RespValue::Type::Error)
    {
        commitWrites();
        if (fd == master_fd)
            throw std::runtime_error(response.str);
        queueOutput(fd, Resp::buildRespString(response));
        return;
    }

    bool fromMaster = fd == master_fd;
    if (fromMaster)
    {
        auto remaining = static_cast<uint64_t>(INT64_MAX - handler.config.master_repl_offset);
        if (frame.size() >= remaining - pendingUpstreamBytes)
            throw std::runtime_error("Replication stream offset exhausted");
        pendingUpstreamBytes += frame.size();
    }

    std::string record;
    if (handler.config.appendonly || (!fromMaster && operation.expiration))
        record = operation.encode();
    if (handler.config.appendonly)
        pendingAof.append(record);

    if (fromMaster)
        pendingWrites.push_back({std::move(operation), fd, {}, frame.size()});
    else
    {
        std::string replicationFrame = operation.expiration ? std::move(record) : std::string(frame);
        pendingWrites.push_back({std::move(operation), fd, std::move(replicationFrame)});
    }

    if (!handler.config.appendonly || pendingAof.size() >= 1024 * 1024 || pendingWrites.size() >= 1024)
        commitWrites();
}

void Server::commitWrites()
{
    if (pendingWrites.empty())
        return;

    bool durable = !handler.config.appendonly || handler.appendAof(pendingAof);
    for (const auto &write : pendingWrites)
    {
        if (durable)
        {
            const auto &operation = write.operation;
            handler.applySet(operation.key, operation.value, operation.expiration);
            if (write.upstreamBytes != 0)
                handler.config.master_repl_offset += static_cast<int64_t>(write.upstreamBytes);
            else
            {
                propagate(write.frame);
                connections.at(write.fd).lastWriteOffset = handler.config.master_repl_offset;
                queueOutput(write.fd, "+OK\r\n");
            }
        }
        else if (write.upstreamBytes != 0)
            upstreamWriteFailed = true;
        else
            queueOutput(write.fd, "-MISCONF unable to persist write to AOF\r\n");
    }
    pendingWrites.clear();
    pendingAof.clear();
    pendingUpstreamBytes = 0;
}

void Server::startLoop(const volatile std::sig_atomic_t &stopRequested)
{
    epoll_event events[64];
    while (!stopRequested)
    {
        checkUpstream();
        int count = epoll_wait(epfd, events, 64, pollTimeout());
        if (count < 0 && errno != EINTR)
            throw std::runtime_error("epoll_wait failed");

        for (int i = 0; i < count; ++i)
        {
            int fd = events[i].data.fd;
            auto ready = events[i].events;
            if (fd == server_fd)
            {
                acceptClient();
                continue;
            }

            try
            {
                if (fd == master_fd && upstreamPhase == UpstreamPhase::Connecting && !masterConnected())
                {
                    closeConnection(fd);
                    continue;
                }
                if (((ready & EPOLLIN) && !readInput(fd)) ||
                    ((ready & EPOLLOUT) && !flushOutput(fd)) ||
                    (ready & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)))
                    closeConnection(fd);
            }
            catch (const std::runtime_error &error)
            {
                std::cerr << error.what() << '\n';
                closeConnection(fd);
            }
        }

        commitWrites();
        finishWaits();
        commitWrites();
        if (requestAcks)
        {
            if (!replicaAcks.empty())
                propagate(Resp::encodeCommand({"REPLCONF", "GETACK", "*"}));
            requestAcks = false;
        }
    }
}
