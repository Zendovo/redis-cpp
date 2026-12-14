#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include "../include/Config.hpp"
#include "../include/Resp.hpp"

using namespace std;

typedef function<void(RedisConfig &)> NoArgHandle;
typedef function<void(RedisConfig &, const string &)> OneArgHandle;

const unordered_map<string, NoArgHandle> NoArgs{
    {"--quiet", [](RedisConfig &s)
     { s.verbose = false; }},
};

const unordered_map<string, OneArgHandle> OneArgs{
    // Writing out the whole lambda
    {"--dir", [](RedisConfig &s, const string &arg)
     {
         s.dir = arg;
     }},
    {"--dbfilename", [](RedisConfig &s, const string &arg)
     {
         s.dbfilename = arg;
     }},
    {"--appendonly", [](RedisConfig &s, const string &arg)
     {
         if (arg != "yes" && arg != "no")
             throw std::runtime_error{"expected yes or no for --appendonly"};
         s.appendonly = arg == "yes";
     }},
    {"--appendfilename", [](RedisConfig &s, const string &arg)
     {
         if (arg.empty())
             throw std::runtime_error{"expected a filename for --appendfilename"};
         s.appendfilename = arg;
     }},
    {"--port", [](RedisConfig &s, const string &arg)
     {
         s.port = stoi(arg);
     }},
    {"--repl-backlog-size", [](RedisConfig &s, const string &arg)
     {
         int64_t bytes;
         if (!Resp::parseInteger(arg, bytes) || bytes <= 0 || static_cast<uint64_t>(bytes) > SIZE_MAX)
             throw std::runtime_error{"expected a positive byte count for --repl-backlog-size"};
         s.replBacklogSize = static_cast<size_t>(bytes);
     }},
    {"--replicaof", [](RedisConfig &s, const string &arg)
     {
         s.isReplica = true;
         s.replicaof = arg;
     }}};

RedisConfig parseConfig(int argc, char *argv[])
{
    RedisConfig config;

    for (int i{1}; i < argc; i++)
    {
        string opt{argv[i]};

        if (auto j{NoArgs.find(opt)}; j != NoArgs.end())
            j->second(config);

        // No, how about a OneArg?
        else if (auto k{OneArgs.find(opt)}; k != OneArgs.end())
        {
            if (++i >= argc)
                throw std::runtime_error{"missing param after " + opt};
            string arg = argv[i];
            // Accept both --replicaof "host port" and --replicaof host port.
            if (opt == "--replicaof" && arg.find(' ') == string::npos && i + 1 < argc)
            {
                arg += ' ';
                arg += argv[++i];
            }
            k->second(config, arg);
        }
        else
            cerr << "unrecognized command-line option " << opt << endl;
    }

    return config;
}