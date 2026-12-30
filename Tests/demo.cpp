#include <iostream>
#include "bus.h"
#include <unistd.h>

#include <thread>

using namespace CAN;

int main () {
    auto can = new Bus("can0");
    can->setLoopback(false);

    std::cout << "isOpen: " << can->isOpen() << std::endl;

    std::cout << "bitrate: " << can->getBitrate() << std::endl;
    if (can->getBitrate() == 0) {
        std::cout << "Setting bitrate to 250000" << std::endl;
        if (!can->setBitrate(250000)) {
            perror("setBitrate failed");
        }
    }
    std::cout << "bitrate: " << can->getBitrate() << std::endl;

    sleep(2);
    bool stop = false;
    
    std::thread sender( [can, &stop](){
        Frame frame{};
        frame.id = 0x201;
        frame.dlc = 8;
    
        for (int i = 0; i < 100; i++) {
            if ( stop ) break;
            frame.data[0] = static_cast<uint8_t>(i + 1);
    
            if (can->send(frame)) {
                //std::cout << "Sent frame " << i + 1 << std::endl;
            } else {
                perror("send failed");
            }
    
            sleep(1);
        }
    });

    can->onMessage([&stop](const Frame& frame){
        if (stop ) return;
        std::cout << "Received frame: id=0x" << std::hex << frame.id
                    << " dlc=" << std::dec << static_cast<int>(frame.dlc)
                    << " data=[";
        for (int i = 0; i < frame.dlc; i++) {
            std::cout << std::hex << static_cast<int>(frame.data[i]);
            if (i < frame.dlc - 1) std::cout << " ";
        }
        std::cout << "]" << std::endl;
    });


    sleep(10);
    stop = true;


    sender.join();
    

    delete can;

}