#include <iostream>

#include "bus.h"
#include <unistd.h>


#include "cantool.h"


int main () {
    uint8_t byte0 = 0b00001000;
    uint8_t byte1 = 0b00000100;
    uint8_t byte2 = 0b00000010;
    uint8_t byte3 = 0b00000001;


    std::cout << CAN::combineBytes(byte0, byte1, byte2, byte3, CAN::LittleEndian) << std::endl;

    std::cout << CAN::getBit( byte0, 3) << std::endl;


    return  0;
}