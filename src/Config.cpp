#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include "../include/Config.hpp"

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
         if (arg[arg.size() - 1] == '/')
             s.dir = arg.substr(0, arg.size() - 1);
         else
             s.dir = arg;
     }},
    {"--dbfilename", [](RedisConfig &s, const string &arg)
     {
         s.dbfilename = arg;
     }},
    {"--port", [](RedisConfig &s, const string &arg)
     {
         s.port = stoi(arg);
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
            // Yes, do we have a parameter?
            if (++i < argc)
                // Yes, handle it!
                k->second(config, {argv[i]});
            else
                // No, and we cannot continue, throw an error
                throw std::runtime_error{"missing param after " + opt};
        else
            cerr << "unrecognized command-line option " << opt << endl;
    }

    return config;
}