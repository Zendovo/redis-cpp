#ifndef RDB_PARSER_HPP
#define RDB_PARSER_HPP

#include <cstdint>
#include <iosfwd>
#include <string>
#include <unordered_map>

struct RdbData
{
    std::unordered_map<std::string, std::string> values;
    std::unordered_map<std::string, int64_t> expirations;
};

int64_t nowInMilliseconds();
RdbData readRdb(std::istream &input);
void writeRdb(std::ostream &output, const RdbData &data);

#endif
