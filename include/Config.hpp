#ifndef CONFIG_HPP
#define CONFIG_HPP

#include <string>

struct RedisConfig
{
    std::string dir;
    std::string dbfilename;
    bool verbose;
    int port = 6379;
};

RedisConfig parseConfig(int argc, char *argv[]);

#endif
