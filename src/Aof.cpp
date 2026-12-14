#include "../include/CommandHandler.hpp"

#include <cerrno>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <fcntl.h>
#include <unistd.h>

namespace
{
bool writeAll(int fd, std::string_view record)
{
    while (!record.empty())
    {
        ssize_t written = write(fd, record.data(), record.size());
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            return false;
        record.remove_prefix(written);
    }
    return true;
}

bool syncFile(int fd)
{
    int result;
    do
        result = fsync(fd);
    while (result < 0 && errno == EINTR);
    return result == 0;
}

void throwFileError(const char *operation)
{
    throw std::system_error(errno, std::generic_category(), operation);
}
}

CommandHandler::~CommandHandler()
{
    if (aofFd >= 0)
        close(aofFd);
}

void CommandHandler::loadPersistence()
{
    std::filesystem::path rdbPath = config.dir + "/" + config.dbfilename;
    if (config.appendonly)
    {
        aofPath = config.dir + "/" + config.appendfilename;
        if (!config.dbfilename.empty() &&
            (std::filesystem::absolute(rdbPath).lexically_normal() ==
             std::filesystem::absolute(aofPath).lexically_normal() ||
             (std::filesystem::exists(rdbPath) && std::filesystem::exists(aofPath) &&
              std::filesystem::equivalent(rdbPath, aofPath))))
            throw std::runtime_error("RDB and AOF must use different files");

        aofFd = open(aofPath.c_str(), O_RDWR | O_APPEND);
        if (aofFd >= 0)
        {
            replayAof();
            return;
        }
        if (errno != ENOENT)
            throwFileError("Opening AOF");
    }

    if (!config.dbfilename.empty() && std::filesystem::exists(rdbPath))
    {
        std::ifstream file(rdbPath, std::ios::binary);
        data = readRdb(file);
    }

    if (config.appendonly)
        replaceAof(data);
}

void CommandHandler::replayAof()
{
    std::ifstream input(aofPath, std::ios::binary);
    if (!input)
        throw std::runtime_error("Failed to read AOF file");

    char chunk[8192];
    std::string buffer;
    off_t validBytes = 0;
    while (input.read(chunk, sizeof(chunk)) || input.gcount() > 0)
    {
        buffer.append(chunk, input.gcount());
        size_t cursor = 0;
        while (cursor < buffer.size())
        {
            size_t consumed = 0;
            auto command = Resp::parseCommand(std::string_view(buffer).substr(cursor), consumed);
            if (!command)
                break;

            auto &args = command->args;
            std::optional<int64_t> expiry;
            if (command->name != "SET" || (args.size() != 3 && args.size() != 5))
                throw std::runtime_error("Invalid command in AOF file");
            if (args.size() == 5)
            {
                int64_t time;
                if (args[3].str != "PXAT" || !Resp::parseInteger(args[4].str, time) || time <= 0)
                    throw std::runtime_error("Invalid expiration in AOF file");
                expiry = time;
            }
            applySet(args[1].str, args[2].str, expiry);
            cursor += consumed;
        }
        validBytes += cursor;
        buffer.erase(0, cursor);
    }
    if (input.bad())
        throw std::runtime_error("Failed while reading AOF file");

    // Keep the complete prefix if a crash interrupted the final record.
    if (!buffer.empty() && (ftruncate(aofFd, validBytes) != 0 || !syncFile(aofFd)))
        throwFileError("Truncating incomplete AOF record");
}

void CommandHandler::replaceAof(const RdbData &snapshot)
{
    std::string temporaryPath = aofPath + ".XXXXXX";
    int fd = mkstemp(temporaryPath.data());
    if (fd < 0)
        throwFileError("Creating AOF");

    try
    {
        auto now = nowInMilliseconds();
        for (const auto &[key, value] : snapshot.values)
        {
            auto expiry = snapshot.expirations.find(key);
            std::optional<int64_t> expiration;
            if (expiry != snapshot.expirations.end())
            {
                if (expiry->second <= now)
                    continue;
                expiration = expiry->second;
            }
            if (!writeAll(fd, SetOperation{key, value, expiration}.encode()))
                throwFileError("Writing AOF");
        }
        if (!syncFile(fd) || rename(temporaryPath.c_str(), aofPath.c_str()) != 0)
            throwFileError("Installing AOF");
    }
    catch (...)
    {
        close(fd);
        unlink(temporaryPath.c_str());
        throw;
    }

    if (aofFd >= 0)
        close(aofFd);
    aofFd = fd;
    aofFailed = false;

    // Persist the new filename as well as the contents of the replacement log.
    auto directory = std::filesystem::path(aofPath).parent_path();
    int directoryFd = open(directory.c_str(), O_RDONLY | O_DIRECTORY);
    if (directoryFd < 0)
        throwFileError("Opening AOF directory");
    bool synced = syncFile(directoryFd);
    int syncError = errno;
    close(directoryFd);
    if (!synced)
        throw std::system_error(syncError, std::generic_category(), "Syncing AOF directory");
}

bool CommandHandler::appendAof(std::string_view records)
{
    if (aofFailed)
        return false;

    off_t start = lseek(aofFd, 0, SEEK_END);
    if (start >= 0 && writeAll(aofFd, records) && syncFile(aofFd))
        return true;

    aofFailed = true;
    if (start >= 0 && ftruncate(aofFd, start) == 0)
        syncFile(aofFd);
    return false;
}
