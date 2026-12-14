#include "../include/RdbParser.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <istream>
#include <ostream>
#include <stdexcept>

int64_t nowInMilliseconds()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

static uint8_t readByte(std::istream &input)
{
    int byte = input.get();
    if (byte == EOF)
        throw std::runtime_error("Truncated RDB file");
    return static_cast<uint8_t>(byte);
}

static uint64_t readLittleEndian(std::istream &input, unsigned bytes)
{
    uint64_t value = 0;
    for (unsigned i = 0; i < bytes; ++i)
        value |= static_cast<uint64_t>(readByte(input)) << (8 * i);
    return value;
}

static uint64_t readLength(std::istream &input, uint8_t first)
{
    if (first < 0x40)
        return first;
    if (first < 0x80)
        return ((first & 0x3F) << 8) | readByte(input);

    if (first != 0x80 && first != 0x81)
        throw std::runtime_error("Invalid RDB length");
    uint64_t length = 0;
    for (unsigned i = 0; i < (first == 0x80 ? 4u : 8u); ++i)
        length = (length << 8) | readByte(input);
    return length;
}

static std::string readBytes(std::istream &input, uint64_t length)
{
    std::string value;
    char buffer[8192];
    while (length != 0)
    {
        auto count = std::min<uint64_t>(length, sizeof(buffer));
        if (!input.read(buffer, count))
            throw std::runtime_error("Truncated RDB string");
        value.append(buffer, count);
        length -= count;
    }
    return value;
}

static std::string readCompressed(std::istream &input)
{
    auto compressedLength = readLength(input, readByte(input));
    auto length = readLength(input, readByte(input));
    std::string compressed = readBytes(input, compressedLength);
    std::string value;

    size_t pos = 0;
    while (pos < compressed.size())
    {
        auto code = static_cast<uint8_t>(compressed[pos++]);
        if (code < 32)
        {
            size_t count = code + 1;
            if (count > compressed.size() - pos || count > length - value.size())
                throw std::runtime_error("Invalid RDB compressed string");
            value.append(compressed, pos, count);
            pos += count;
            continue;
        }

        size_t count = code >> 5;
        if (count == 7 && pos < compressed.size())
            count += static_cast<uint8_t>(compressed[pos++]);
        count += 2;
        if (pos == compressed.size() || count > length - value.size())
            throw std::runtime_error("Invalid RDB compressed string");
        size_t distance = ((code & 0x1F) << 8) + static_cast<uint8_t>(compressed[pos++]) + 1;
        if (distance > value.size())
            throw std::runtime_error("Invalid RDB compressed string");
        while (count-- > 0)
            value.push_back(value[value.size() - distance]);
    }
    if (value.size() != length)
        throw std::runtime_error("Invalid RDB compressed string");
    return value;
}

static std::string readString(std::istream &input, bool legacy = false)
{
    uint8_t first = readByte(input);
    if (legacy)
        return readBytes(input, first);
    switch (first)
    {
    case 0xC0: return std::to_string(static_cast<int8_t>(readLittleEndian(input, 1)));
    case 0xC1: return std::to_string(static_cast<int16_t>(readLittleEndian(input, 2)));
    case 0xC2: return std::to_string(static_cast<int32_t>(readLittleEndian(input, 4)));
    case 0xC3: return readCompressed(input);
    default: return readBytes(input, readLength(input, first));
    }
}

RdbData readRdb(std::istream &input)
{
    if (readBytes(input, 5) != "REDIS")
        throw std::runtime_error("Invalid RDB header");
    // The project's old REDIS0003 writer used raw, single-byte string lengths.
    bool legacy = readBytes(input, 4) == "0003";

    RdbData data;
    int64_t expiration = -1;
    auto now = nowInMilliseconds();
    while (true)
    {
        switch (readByte(input))
        {
        case 0xFF:
            return data;
        case 0xFE:
            readLength(input, readByte(input));
            break;
        case 0xFB:
            readLength(input, readByte(input));
            readLength(input, readByte(input));
            break;
        case 0xFA:
            readString(input);
            readString(input);
            break;
        case 0xF8:
            readLength(input, readByte(input));
            break;
        case 0xF9:
            readByte(input);
            break;
        case 0xFC:
            expiration = static_cast<int64_t>(readLittleEndian(input, 8));
            break;
        case 0xFD:
            expiration = readLittleEndian(input, 4) * 1000;
            break;
        case 0x00:
        {
            auto key = readString(input, legacy);
            auto value = readString(input, legacy);
            if (expiration == -1 || expiration > now)
            {
                data.values[key] = std::move(value);
                if (expiration != -1)
                    data.expirations[key] = expiration;
                else
                    data.expirations.erase(key);
            }
            expiration = -1;
            break;
        }
        default:
            throw std::runtime_error("Unsupported RDB record type");
        }
    }
}

static void writeString(std::ostream &output, const std::string &value)
{
    size_t length = value.size();
    if (length < 0x40)
        output.put(static_cast<char>(length));
    else if (length < 0x4000)
    {
        output.put(static_cast<char>(0x40 | (length >> 8)));
        output.put(static_cast<char>(length & 0xFF));
    }
    else
    {
        output.put(0x81);
        for (int shift = 56; shift >= 0; shift -= 8)
            output.put(static_cast<char>((static_cast<uint64_t>(length) >> shift) & 0xFF));
    }
    output.write(value.data(), length);
}

void writeRdb(std::ostream &output, const RdbData &data)
{
    output.write("REDIS0009\xFE\x00", 11);
    auto now = nowInMilliseconds();
    for (const auto &[key, value] : data.values)
    {
        auto expiry = data.expirations.find(key);
        if (expiry != data.expirations.end())
        {
            if (expiry->second <= now)
                continue;
            output.put(static_cast<char>(0xFC));
            for (unsigned shift = 0; shift < 64; shift += 8)
                output.put(static_cast<char>((static_cast<uint64_t>(expiry->second) >> shift) & 0xFF));
        }
        output.put(0);
        writeString(output, key);
        writeString(output, value);
    }
    output.put(static_cast<char>(0xFF));
    // Redis uses a zero checksum for snapshots with checksum generation disabled.
    output.write("\0\0\0\0\0\0\0\0", 8);
    if (!output)
        throw std::runtime_error("Failed to write RDB snapshot");
}
