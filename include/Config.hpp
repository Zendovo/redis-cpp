#ifndef CONFIG_HPP
#define CONFIG_HPP

#include <cstdint>
#include <string>

struct RedisConfig
{
    std::string dir = ".";
    std::string dbfilename;
    bool verbose = true;
    bool appendonly = false;
    std::string appendfilename = "appendonly.aof";
    int port = 6379;

    bool isReplica = false;
    std::string replicaof;
    std::string master_replid;
    int64_t master_repl_offset = 0;
    size_t replica_count = 0;
    size_t replBacklogSize = 1024 * 1024;
    bool masterLinkUp = false;
};

RedisConfig parseConfig(int argc, char *argv[]);

#endif
