#include "../include/Server.hpp"

#include <algorithm>
#include <cerrno>
#include <netdb.h>
#include <sstream>
#include <stdexcept>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

namespace
{
constexpr auto handshakeTimeout = std::chrono::seconds(30);
}

void Server::resolveMaster()
{
    std::istringstream config(handler.config.replicaof);
    std::string host, port, extra;
    int64_t portNumber;
    if (!(config >> host >> port) || config >> extra ||
        !Resp::parseInteger(port, portNumber) || portNumber < 1 || portNumber > 65535)
        throw std::runtime_error("Expected --replicaof host port");

    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *addresses;
    if (getaddrinfo(host.c_str(), port.c_str(), &hints, &addresses) != 0)
        throw std::runtime_error("Failed to resolve master address");

    for (auto *address = addresses; address; address = address->ai_next)
    {
        MasterAddress endpoint{};
        endpoint.length = address->ai_addrlen;
        if (endpoint.length > sizeof(endpoint.address))
            continue;
        std::copy_n(reinterpret_cast<const char *>(address->ai_addr), endpoint.length,
                    reinterpret_cast<char *>(&endpoint.address));
        masterAddresses.push_back(endpoint);
    }
    freeaddrinfo(addresses);
    if (masterAddresses.empty())
        throw std::runtime_error("Master address has no usable endpoints");
}

void Server::tryConnectToMaster()
{
    const auto &endpoint = masterAddresses[nextAddress];
    nextAddress = (nextAddress + 1) % masterAddresses.size();
    int fd = socket(endpoint.address.ss_family, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
    {
        upstreamDeadline = Clock::now() + std::chrono::milliseconds(200);
        return;
    }

    int connected = connect(fd, reinterpret_cast<const sockaddr *>(&endpoint.address), endpoint.length);
    if (connected < 0 && errno != EINPROGRESS)
    {
        close(fd);
        upstreamDeadline = Clock::now() + std::chrono::milliseconds(200);
        return;
    }

    addConnection(fd, connected < 0);
    master_fd = fd;
    upstreamPhase = UpstreamPhase::Connecting;
    upstreamDeadline = Clock::now() + handshakeTimeout;
    if (connected == 0 && !masterConnected())
        closeConnection(fd);
}

void Server::checkUpstream()
{
    if (!handler.config.isReplica)
        return;
    if (master_fd < 0)
    {
        if (Clock::now() >= upstreamDeadline)
            tryConnectToMaster();
        return;
    }

    if (upstreamWriteFailed ||
        (upstreamPhase != UpstreamPhase::Streaming && Clock::now() >= upstreamDeadline))
        closeConnection(master_fd);
}

bool Server::masterConnected()
{
    int error = 0;
    socklen_t size = sizeof(error);
    if (getsockopt(master_fd, SOL_SOCKET, SO_ERROR, &error, &size) < 0 || error != 0)
        return false;
    upstreamPhase = UpstreamPhase::Ping;
    upstreamDeadline = Clock::now() + handshakeTimeout;
    queueOutput(master_fd, Resp::encodeCommand({"PING"}));
    return true;
}

void Server::readUpstreamHandshake()
{
    auto &input = connections.at(master_fd).input;
    auto &config = handler.config;
    upstreamDeadline = Clock::now() + handshakeTimeout;
    while (upstreamPhase != UpstreamPhase::Streaming)
    {
        if (upstreamPhase == UpstreamPhase::Snapshot)
        {
            if (input.size() < snapshotLength)
                return;
            // If replacing local persistence fails, only a new full snapshot can resume sync.
            config.master_replid.clear();
            handler.loadSnapshot(input.substr(0, snapshotLength));
            input.erase(0, snapshotLength);
            config.master_repl_offset = snapshotOffset;
            config.master_replid = std::move(snapshotReplId);
            handler.saveToRdb();
            upstreamPhase = UpstreamPhase::Streaming;
            break;
        }

        size_t end = input.find("\r\n");
        if (end == std::string::npos)
        {
            if (input.size() > 4096)
            {
                // A Redis master can send newline keepalives while preparing a snapshot.
                input.erase(0, input.find_first_not_of('\n'));
                if (input.size() > 4096)
                    throw std::runtime_error("Invalid replication handshake line");
            }
            return;
        }
        std::string line = input.substr(0, end);
        input.erase(0, end + 2);
        line.erase(0, line.find_first_not_of('\n'));
        switch (upstreamPhase)
        {
        case UpstreamPhase::Ping:
        case UpstreamPhase::ListeningPort:
        case UpstreamPhase::Capabilities:
            if (!line.starts_with('+'))
                throw std::runtime_error("Master refused replication handshake");
            if (upstreamPhase == UpstreamPhase::Ping)
            {
                queueOutput(master_fd, Resp::encodeCommand(
                    {"REPLCONF", "listening-port", std::to_string(config.port)}));
                upstreamPhase = UpstreamPhase::ListeningPort;
            }
            else if (upstreamPhase == UpstreamPhase::ListeningPort)
            {
                queueOutput(master_fd, Resp::encodeCommand({"REPLCONF", "capa", "psync2"}));
                upstreamPhase = UpstreamPhase::Capabilities;
            }
            else
            {
                if (config.master_replid.empty())
                    queueOutput(master_fd, Resp::encodeCommand({"PSYNC", "?", "-1"}));
                else
                    queueOutput(master_fd, Resp::encodeCommand(
                        {"PSYNC", config.master_replid, std::to_string(config.master_repl_offset + 1)}));
                upstreamPhase = UpstreamPhase::SyncReply;
            }
            break;
        case UpstreamPhase::SyncReply:
        {
            std::istringstream reply(line);
            std::string type, offset;
            reply >> type;
            if (type == "+CONTINUE" && !config.master_replid.empty())
            {
                std::string id;
                if (reply >> id)
                    config.master_replid = std::move(id);
                upstreamPhase = UpstreamPhase::Streaming;
                break;
            }
            if (type != "+FULLRESYNC" || !(reply >> snapshotReplId >> offset) ||
                !Resp::parseInteger(offset, snapshotOffset) || snapshotOffset < 0 ||
                snapshotOffset == INT64_MAX)
                throw std::runtime_error("Expected FULLRESYNC or CONTINUE from master");
            upstreamPhase = UpstreamPhase::SnapshotHeader;
            break;
        }
        case UpstreamPhase::SnapshotHeader:
        {
            int64_t length;
            if (!line.starts_with('$') ||
                !Resp::parseInteger(std::string_view(line).substr(1), length) || length < 0 ||
                static_cast<uint64_t>(length) > SIZE_MAX)
                throw std::runtime_error("Invalid replication snapshot length");
            snapshotLength = static_cast<size_t>(length);
            upstreamPhase = UpstreamPhase::Snapshot;
            break;
        }
        default:
            throw std::runtime_error("Unexpected replication handshake state");
        }
    }
    config.masterLinkUp = true;
}

void Server::syncReplica(int fd, const RespArray &args)
{
    auto &config = handler.config;
    const int64_t end = config.master_repl_offset + 1;
    int64_t requested;
    if (args[1].str == config.master_replid && Resp::parseInteger(args[2].str, requested) &&
        requested >= end - static_cast<int64_t>(backlogBytes) && requested <= end)
    {
        auto frame = backlog.begin();
        auto offset = end - static_cast<int64_t>(backlogBytes);
        while (offset < requested && frame != backlog.end())
            offset += static_cast<int64_t>((frame++)->size());
        if (offset == requested)
        {
            queueOutput(fd, "+CONTINUE\r\n");
            for (; frame != backlog.end(); ++frame)
                queueOutput(fd, *frame);
            replicaAcks.emplace(fd, requested - 1);
        }
    }
    if (!replicaAcks.contains(fd))
    {
        startFullSync(fd);
        replicaAcks.emplace(fd, 0);
    }

    config.replica_count = replicaAcks.size();
    if (std::any_of(connections.begin(), connections.end(),
        [](const auto &entry) { return entry.second.wait.has_value(); }))
        requestAcks = true;
}

void Server::startFullSync(int fd)
{
    auto snapshot = handler.snapshot();
    auto &config = handler.config;
    queueOutput(fd, "+FULLRESYNC " + config.master_replid + " " +
                    std::to_string(config.master_repl_offset) + "\r\n$" +
                    std::to_string(snapshot.size()) + "\r\n");
    queueOutput(fd, snapshot);
}

void Server::recordReplicaAck(int fd, const Command &command)
{
    const auto &args = command.args;
    int64_t offset;
    if (command.name == "REPLCONF" && args.size() == 3 &&
        strcasecmp(args[1].str.c_str(), "ACK") == 0 &&
        Resp::parseInteger(args[2].str, offset) && offset >= 0 &&
        offset <= handler.config.master_repl_offset)
    {
        auto &ack = replicaAcks.at(fd);
        ack = std::max(ack, offset);
    }
}

void Server::propagate(std::string_view bytes)
{
    auto &config = handler.config;
    if (bytes.size() >= static_cast<uint64_t>(INT64_MAX - config.master_repl_offset))
        throw std::runtime_error("Replication stream offset exhausted");
    config.master_repl_offset += static_cast<int64_t>(bytes.size());

    if (bytes.size() > config.replBacklogSize)
    {
        backlog.clear();
        backlogBytes = 0;
    }
    else
    {
        while (backlogBytes > config.replBacklogSize - bytes.size())
        {
            backlogBytes -= backlog.front().size();
            backlog.pop_front();
        }
        backlog.emplace_back(bytes);
        backlogBytes += bytes.size();
    }

    for (const auto &[fd, offset] : replicaAcks)
        queueOutput(fd, bytes);
}

void Server::applyReplication(Command &command, size_t bytes)
{
    const auto &args = command.args;
    if (command.name == "REPLCONF" && args.size() == 3 &&
        strcasecmp(args[1].str.c_str(), "GETACK") == 0)
    {
        // ACK describes the stream position before this GETACK frame.
        queueOutput(master_fd, Resp::encodeCommand(
            {"REPLCONF", "ACK", std::to_string(handler.config.master_repl_offset)}));
    }
    else if (command.name != "PING" &&
             !(command.name == "SELECT" && args.size() == 2 && args[1].str == "0"))
    {
        throw std::runtime_error("Unsupported command on replication stream");
    }

    if (bytes >= static_cast<uint64_t>(INT64_MAX - handler.config.master_repl_offset))
        throw std::runtime_error("Replication stream offset exhausted");
    handler.config.master_repl_offset += static_cast<int64_t>(bytes);
}

int64_t Server::countAcknowledged(int64_t offset) const
{
    return std::count_if(replicaAcks.begin(), replicaAcks.end(),
        [offset](const auto &replica) { return replica.second >= offset; });
}

void Server::handleWait(int fd, const RespArray &args)
{
    int64_t replicas, timeout;
    if (handler.config.isReplica)
        queueOutput(fd, "-ERR WAIT cannot be used with replica instances.\r\n");
    else if (args.size() != 3)
        queueOutput(fd, "-ERR wrong number of arguments for 'WAIT' command\r\n");
    else if (!Resp::parseInteger(args[1].str, replicas) || replicas < 0 ||
             !Resp::parseInteger(args[2].str, timeout) || timeout < 0)
        queueOutput(fd, "-ERR invalid replica count or timeout for 'WAIT' command\r\n");
    else
    {
        auto &connection = connections.at(fd);
        int64_t count = countAcknowledged(connection.lastWriteOffset);
        if (count >= replicas)
        {
            queueOutput(fd, Resp::buildRespString(RespValue::integer_f(count)));
            return;
        }

        Wait wait{connection.lastWriteOffset, replicas, std::nullopt};
        if (timeout > 0)
        {
            auto now = Clock::now();
            auto maxTimeout = std::chrono::duration_cast<std::chrono::milliseconds>(
                Clock::time_point::max() - now).count();
            wait.deadline = now + std::chrono::milliseconds(std::min(timeout, maxTimeout));
        }
        connection.wait = wait;
        requestAcks = true;
    }
}

void Server::finishWaits()
{
    for (auto it = connections.begin(); it != connections.end();)
    {
        auto &[fd, connection] = *it++;
        if (!connection.wait)
            continue;
        auto &wait = *connection.wait;
        int64_t count = countAcknowledged(wait.offset);
        if (count < wait.replicas && (!wait.deadline || Clock::now() < *wait.deadline))
            continue;

        queueOutput(fd, Resp::buildRespString(RespValue::integer_f(count)));
        connection.wait.reset();
        processInput(fd);
    }
}

int Server::pollTimeout() const
{
    // Bound shutdown latency when a signal arrives just before epoll_wait.
    int64_t timeout = 1000;
    auto now = Clock::now();
    if (handler.config.isReplica && (master_fd < 0 || upstreamPhase != UpstreamPhase::Streaming))
        timeout = std::min<int64_t>(timeout, std::chrono::ceil<std::chrono::milliseconds>(
            upstreamDeadline - now).count());
    for (const auto &[fd, connection] : connections)
    {
        if (connection.wait && connection.wait->deadline)
        {
            auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
                *connection.wait->deadline - now).count();
            timeout = std::min<int64_t>(timeout, remaining);
        }
    }
    return static_cast<int>(std::max<int64_t>(0, timeout));
}
