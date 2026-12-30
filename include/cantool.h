#pragma once

#include <cstdint>

namespace CAN {

enum ByteOrder {
    LittleEndian = 0,
    BigEndian = 1
};

bool getBit(const uint8_t byte, int bit);
uint64_t getBits(
    const uint8_t* data,
    int startBit,
    int length,
    ByteOrder order = LittleEndian);



void setBit(uint8_t& byte, int bit, bool value);
void setBits(
    uint8_t* data,
    int startBit,
    int length,
    uint64_t value,
    ByteOrder order = LittleEndian);
    
uint16_t combineBytes(
    uint8_t byte1, uint8_t byte2,
    ByteOrder order = LittleEndian);

uint32_t combineBytes(
    uint8_t byte1, uint8_t byte2,
    uint8_t byte3, uint8_t byte4,
    ByteOrder order = LittleEndian);

} // namespace CAN