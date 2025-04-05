#ifndef RDB_PARSER_HPP
#define RDB_PARSER_HPP

#include <string>
#include <unordered_map>

std::pair<std::unordered_map<std::string, std::string>, std::unordered_map<std::string, long>> parseRdb(const std::string &rdbFilePath);

#endif