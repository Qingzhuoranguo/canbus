#include "cantool.h"
#include <initializer_list>
#include <stdexcept>

namespace CAN {

bool getBit(const uint8_t byte, int bit)
{
    return (byte >> bit) & 0x01;
}

uint64_t getBits(const uint8_t* data,
                 int startBit,
                 int length,
                 ByteOrder order)
{
    uint64_t result = 0;
    int pos = startBit;

    for (int i = 0; i < length; ++i) {
        bool bit = getBit(data[pos / 8], pos % 8);

        if (order == LittleEndian) {
            result |= static_cast<uint64_t>(bit) << i;
            ++pos;
        } else {
            result = (result << 1) | bit;
            pos = (pos % 8 == 0) ? pos + 15 : pos - 1;
        }
    }

    return result;
}


void setBit(uint8_t& byte, int bit, bool value)
{
    if (value)
        byte |= (1u << bit);
    else
        byte &= ~(1u << bit);
}


void setBits(uint8_t* data,
             int startBit,
             int length,
             uint64_t value,
             ByteOrder order)
{
    int pos = startBit;

    for (int i = 0; i < length; ++i) {
        if (order == LittleEndian) {
            setBit(data[pos / 8], pos % 8,
                   (value >> i) & 1);

            ++pos;
        } else {
            setBit(data[pos / 8], pos % 8,
                   (value >> (length - 1 - i)) & 1);

            pos = (pos % 8 == 0) ? pos + 15 : pos - 1;
        }
    }
}

static uint64_t combineBytes(
    std::initializer_list<uint8_t> bytes,
    ByteOrder order)
{
    if (bytes.size() > 8)
        throw std::invalid_argument("Maximum 8 bytes allowed");

    uint64_t result = 0;

    if (order == LittleEndian) {
        unsigned int shift = 0;

        for (auto byte : bytes) {
            result |= static_cast<uint64_t>(byte) << shift;
            shift += 8;
        }
    } else {
        for (auto byte : bytes) {
            result = (result << 8) | byte;
        }
    }

    return result;
}

uint16_t combineBytes(uint8_t byte1, uint8_t byte2,
                      ByteOrder order)
{
    return static_cast<uint16_t>(
        combineBytes({byte1, byte2}, order));
}

uint32_t combineBytes(uint8_t byte1, uint8_t byte2,
                      uint8_t byte3, uint8_t byte4,
                      ByteOrder order)
{
    return static_cast<uint32_t>(
        combineBytes({byte1, byte2, byte3, byte4}, order));
}

} // namespace CAN