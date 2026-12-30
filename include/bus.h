#pragma once

#include <cstdint>
#include <string>
#include <memory>
#include <functional>
#include <vector>

namespace CAN {

struct Frame {
    uint32_t id = 0;
    uint8_t dlc = 0;
    uint8_t data[8]{};

    bool extended = false;
    bool remote = false;
    bool error = false;
};

struct Filter {
    uint32_t id;
    uint32_t mask;
};

class Bus {
public:
    using MessageCallback =
        std::function<void(const Frame&)>;

    using ErrorCallback =
        std::function<void(int)>;

    explicit Bus(const std::string& interface);
    ~Bus();

    Bus(const Bus&) = delete;
    Bus& operator=(const Bus&) = delete;

    // Socket operations
    bool isOpen() const;
    bool open();
    void close();

    // Communication
    bool send(const Frame& frame);
    int recv(Frame& frame, int timeout = -1);

    void onMessage(MessageCallback callback);
    void onError(ErrorCallback callback);

    // Socket configuration
    bool setFilters(const std::vector<Filter>& filters);
    bool clearFilters();
    bool setLoopback(bool enabled);
    bool setReceiveOwnMessages(bool enabled);

    // Network interface configuration
    bool setBitrate(uint32_t bitrate);
    uint32_t getBitrate() const;

    bool up();
    bool down();
    bool isUp() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};



} //namespace CAN