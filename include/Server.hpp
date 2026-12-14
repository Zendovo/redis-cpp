#ifndef SERVER_HPP
#define SERVER_HPP

#include <chrono>
#include <csignal>
#include <deque>
#include <sys/socket.h>
#include <optional>
#include <unordered_map>

#include "CommandHandler.hpp"

class Server
{
public:
    explicit Server(int fd);
    void startLoop(const volatile std::sig_atomic_t &stopRequested);

private:
    using Clock = std::chrono::steady_clock;

    struct Wait
    {
        int64_t offset;
        int64_t replicas;
        std::optional<Clock::time_point> deadline;
    };

    struct Connection
    {
        std::string input;
        std::string output;
        size_t sent = 0;
        int64_t lastWriteOffset = 0;
        std::optional<Wait> wait;
    };

    struct PendingWrite
    {
        SetOperation operation;
        int fd;
        std::string frame;
        size_t upstreamBytes = 0;
    };

    struct MasterAddress
    {
        sockaddr_storage address;
        socklen_t length;
    };

    enum class UpstreamPhase
    {
        Connecting, Ping, ListeningPort, Capabilities, SyncReply, SnapshotHeader, Snapshot, Streaming
    };

    int epfd;
    int server_fd;
    int master_fd = -1;
    CommandHandler &handler = *CommandHandler::getInstance();
    std::unordered_map<int, Connection> connections;
    std::unordered_map<int, int64_t> replicaAcks;
    bool requestAcks = false;

    std::vector<PendingWrite> pendingWrites;
    std::string pendingAof;
    bool upstreamWriteFailed = false;
    uint64_t pendingUpstreamBytes = 0;

    std::deque<std::string> backlog;
    size_t backlogBytes = 0;

    std::vector<MasterAddress> masterAddresses;
    size_t nextAddress = 0;
    UpstreamPhase upstreamPhase = UpstreamPhase::Connecting;
    Clock::time_point upstreamDeadline = Clock::now();
    std::string snapshotReplId;
    int64_t snapshotOffset = 0;
    size_t snapshotLength = 0;

    void resolveMaster();
    void tryConnectToMaster();
    void checkUpstream();
    bool masterConnected();
    void readUpstreamHandshake();
    void addConnection(int fd, bool connecting = false);
    void closeConnection(int fd);
    void acceptClient();
    bool readInput(int fd);
    bool flushOutput(int fd);
    void queueOutput(int fd, std::string_view bytes);
    void updateInterest(int fd, bool writable);

    void processInput(int fd);
    void handleCommand(int fd, Command &command);
    void handleSet(int fd, const Command &command, std::string_view frame);
    void commitWrites();
    void syncReplica(int fd, const RespArray &args);
    void startFullSync(int fd);
    void recordReplicaAck(int fd, const Command &command);
    void applyReplication(Command &command, size_t bytes);
    void propagate(std::string_view bytes);

    void handleWait(int fd, const RespArray &args);
    int64_t countAcknowledged(int64_t offset) const;
    void finishWaits();
    int pollTimeout() const;
};

#endif
