#ifndef CONFIG_HPP
#define CONFIG_HPP

#include <string>

struct RedisConfig
{
    std::string dir;
    std::string dbfilename;
    bool verbose;
    int port = 6379;

    bool isReplica = false;
    std::string replicaof;
    std::string master_replid;
    int master_repl_offset = 0;
};

RedisConfig parseConfig(int argc, char *argv[]);

#endif
