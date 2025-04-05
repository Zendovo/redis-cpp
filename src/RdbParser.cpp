#include <iostream>
#include <cstring>
#include <arpa/inet.h>
#include <vector>
#include "../include/RdbParser.hpp"

std::pair<std::unordered_map<std::string, std::string>, std::unordered_map<std::string, long>> parseRdb(const std::string &rdbFilePath) {
    std::unordered_map<std::string, std::string> kv_store;
    std::unordered_map<std::string, long> kexp_store;
    std::pair<std::unordered_map<std::string, std::string>, std::unordered_map<std::string, long>> data{kv_store, kexp_store};

    FILE *file = fopen(rdbFilePath.c_str(), "rb");
    if (!file) {
        std::cerr << "Error opening RDB file: " << rdbFilePath << std::endl;
        return data;
    }

    char header[6] = {'\0'};
    if (fread(header, 1, 5, file) != 5) {
        std::cerr << "Failed to read header" << std::endl;
        fclose(file);
        return data;
    }
    
    if (strcmp(header, "REDIS") != 0) {
        std::cerr << "Invalid RDB file format" << std::endl;
        fclose(file);
        return data;
    }

    bool start_found = false;
    while (true) {
        char type;

        if (fread(&type, 1, 1, file) != 1) break;
        if (type == (char)0xFF) break; // End of RDB file

        if (type == (char)0xFE) {
            fread(&type, 1, 1, file); // Skip DB selection
            start_found = true;
            continue;
        }

        if (!start_found) continue;

        if (type == (char)0xFB) {
            fread(&type, 1, 1, file); // Skip resizedb field
            fread(&type, 1, 1, file); // Skip resizedb field
            continue;
        }

        unsigned long expiry;
        bool has_expiry = false;
        if (type == (char)0xFC) {
            if (fread(&expiry, sizeof(expiry), 1, file) != 1) break;
            has_expiry = true; // Set the flag to true when expiry is read

            if (fread(&type, 1, 1, file) != 1) break; // read value type
        }

        // Skip checking for type field
        // Assume string type for simplicity

        uint8_t keyLength;
        if (fread(&keyLength, sizeof(keyLength), 1, file) != 1) break;

        std::vector<char> key(keyLength);
        if (fread(key.data(), 1, keyLength, file) != keyLength) break;

        uint8_t valueLength;
        if (fread(&valueLength, sizeof(valueLength), 1, file) != 1) break;

        std::vector<char> value(valueLength);
        if (fread(value.data(), 1, valueLength, file) != valueLength) break;

        data.first[std::string(key.begin(), key.end())] = std::string(value.begin(), value.end());
        if (has_expiry) data.second[std::string(key.begin(), key.end())] = expiry;
    }

    fclose(file);
    return data;
}
