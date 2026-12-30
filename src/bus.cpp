#include "bus.h"

#include <cerrno>
#include <cstring>
#include <mutex>
#include <thread>
#include <chrono>
#include <condition_variable>
#include <utility>

#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/eventfd.h>
#include <net/if.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <linux/can/netlink.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>

namespace {
struct Fd {
    int fd;
    explicit Fd(int value) : fd(value) {}
    ~Fd() { if (fd >= 0) ::close(fd); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
};

struct LinkRequest {
    nlmsghdr header;
    ifinfomsg info;
    char attrs[512];
};

bool addAttr(LinkRequest& req, unsigned short type,
             const void* data, size_t size) {
    size_t offset = NLMSG_ALIGN(req.header.nlmsg_len);
    size_t length = RTA_LENGTH(size);
    size_t end = offset + RTA_ALIGN(length);
    if (end > sizeof(req)) return false;
    auto* attr = reinterpret_cast<rtattr*>(
        reinterpret_cast<char*>(&req) + offset);
    attr->rta_type = type;
    attr->rta_len = length;
    if (size) std::memcpy(RTA_DATA(attr), data, size);
    req.header.nlmsg_len = end;
    return true;
}

rtattr* beginNest(LinkRequest& req, unsigned short type) {
    size_t offset = NLMSG_ALIGN(req.header.nlmsg_len);
    if (!addAttr(req, type, nullptr, 0)) return nullptr;
    return reinterpret_cast<rtattr*>(reinterpret_cast<char*>(&req) + offset);
}

void endNest(LinkRequest& req, rtattr* attr) {
    attr->rta_len = reinterpret_cast<char*>(&req) + req.header.nlmsg_len
                  - reinterpret_cast<char*>(attr);
}

bool initLink(LinkRequest& req, const std::string& name, int type) {
    unsigned index = if_nametoindex(name.c_str());
    if (!index) return false;
    req.header.nlmsg_len = NLMSG_LENGTH(sizeof(ifinfomsg));
    req.header.nlmsg_type = type;
    req.header.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
    req.header.nlmsg_seq = 1;
    req.info.ifi_family = AF_UNSPEC;
    req.info.ifi_index = index;
    return true;
}

int transact(LinkRequest& req,
             const std::function<void(nlmsghdr*)>& handler = {}) {
    Fd sock(::socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE));
    if (sock.fd < 0) return -errno;
    sockaddr_nl local{};
    local.nl_family = AF_NETLINK;
    if (::bind(sock.fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) < 0)
        return -errno;
    timeval timeout{};
    timeout.tv_sec = 2;
    if (::setsockopt(sock.fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0)
        return -errno;
    sockaddr_nl kernel{};
    kernel.nl_family = AF_NETLINK;
    if (::sendto(sock.fd, &req, req.header.nlmsg_len, 0,
                 reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) < 0)
        return -errno;
    alignas(nlmsghdr) char buffer[32768];
    for (;;) {
        sockaddr_nl sender{};
        iovec iov{buffer, sizeof(buffer)};
        msghdr packet{};
        packet.msg_name = &sender;
        packet.msg_namelen = sizeof(sender);
        packet.msg_iov = &iov;
        packet.msg_iovlen = 1;
        ssize_t n = ::recvmsg(sock.fd, &packet, 0);
        if (n < 0) { if (errno == EINTR) continue; return -errno; }
        if (!n || (packet.msg_flags & MSG_TRUNC)) return -EIO;
        if (sender.nl_pid != 0) continue;
        int remaining = static_cast<int>(n);
        for (auto* msg = reinterpret_cast<nlmsghdr*>(buffer);
             NLMSG_OK(msg, remaining); msg = NLMSG_NEXT(msg, remaining)) {
            if (msg->nlmsg_seq != req.header.nlmsg_seq) continue;
            if (msg->nlmsg_type == NLMSG_ERROR) {
                if (msg->nlmsg_len < NLMSG_LENGTH(sizeof(nlmsgerr))) return -EIO;
                return reinterpret_cast<nlmsgerr*>(NLMSG_DATA(msg))->error;
            }
            if (msg->nlmsg_type == NLMSG_DONE) return 0;
            if (handler) handler(msg);
        }
    }
}

bool queryLink(const std::string& name, unsigned& flags, uint32_t& bitrate) {
    LinkRequest req{};
    if (!initLink(req, name, RTM_GETLINK)) return false;
    bool found = false;
    return transact(req, [&](nlmsghdr* msg) {
        if (msg->nlmsg_type != RTM_NEWLINK ||
            msg->nlmsg_len < NLMSG_LENGTH(sizeof(ifinfomsg))) return;
        auto* info = reinterpret_cast<ifinfomsg*>(NLMSG_DATA(msg));
        flags = info->ifi_flags;
        found = true;
        int len = IFLA_PAYLOAD(msg);
        for (auto* a = IFLA_RTA(info); RTA_OK(a, len); a = RTA_NEXT(a, len)) {
            if ((a->rta_type & NLA_TYPE_MASK) != IFLA_LINKINFO) continue;
            int l = RTA_PAYLOAD(a);
            for (auto* b = reinterpret_cast<rtattr*>(RTA_DATA(a));
                 RTA_OK(b, l); b = RTA_NEXT(b, l)) {
                if ((b->rta_type & NLA_TYPE_MASK) != IFLA_INFO_DATA) continue;
                int d = RTA_PAYLOAD(b);
                for (auto* c = reinterpret_cast<rtattr*>(RTA_DATA(b));
                     RTA_OK(c, d); c = RTA_NEXT(c, d)) {
                    if ((c->rta_type & NLA_TYPE_MASK) != IFLA_CAN_BITTIMING ||
                        RTA_PAYLOAD(c) < sizeof(can_bittiming)) continue;
                    can_bittiming timing{};
                    std::memcpy(&timing, RTA_DATA(c), sizeof(timing));
                    bitrate = timing.bitrate;
                }
            }
        }
    }) == 0 && found;
}

bool setLinkState(const std::string& name, bool up) {
    LinkRequest req{};
    if (!initLink(req, name, RTM_NEWLINK)) return false;
    req.info.ifi_change = IFF_UP;
    req.info.ifi_flags = up ? IFF_UP : 0;
    return transact(req) == 0;
}
}


namespace CAN {

struct Bus::Impl {
    explicit Impl(const std::string& name) : interface(name) {}
    const std::string interface;
    int fd = -1, wakeFd = -1;
    mutable std::mutex state;
    std::mutex lifecycle;
    std::condition_variable cv;
    std::thread worker;
    bool closing = false, sync = false, async = false, running = false;
    MessageCallback message;
    ErrorCallback error;

    // Called with state locked.
    void wake() {
        uint64_t value = 1;
        if (wakeFd >= 0) {
            ssize_t n;
            do { n = ::write(wakeFd, &value, sizeof(value)); }
            while (n < 0 && errno == EINTR);
        }
    }
    void clearWake() {
        uint64_t value;
        if (wakeFd >= 0) {
            ssize_t n;
            do { n = ::read(wakeFd, &value, sizeof(value)); }
            while (n < 0 && errno == EINTR);
        }
    }
    bool option(int opt, const void* data, socklen_t size) {
        std::lock_guard<std::mutex> lock(state);
        return fd >= 0 && !closing &&
            ::setsockopt(fd, SOL_CAN_RAW, opt, data, size) == 0;
    }
    int receive(Frame& frame, int timeout);
    void loop();
    void stopAsync();
    void report(int code) {
        ErrorCallback cb;
        { std::lock_guard<std::mutex> lock(state); cb = error; }
        if (cb) { try { cb(code); } catch (...) {} }
    }
};

Bus::Bus(const std::string& interface) : m_impl(new Impl(interface)) { open(); }
Bus::~Bus() { close(); }

bool Bus::isOpen() const {
    std::lock_guard<std::mutex> lock(m_impl->state);
    return m_impl->fd >= 0 && !m_impl->closing;
}

bool Bus::open() {
    auto& p = *m_impl;
    std::lock_guard<std::mutex> life(p.lifecycle);
    std::lock_guard<std::mutex> lock(p.state);
    if (p.fd >= 0) return true;
    unsigned index = if_nametoindex(p.interface.c_str());
    if (!index) return false;
    Fd sock(::socket(PF_CAN, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, CAN_RAW));
    if (sock.fd < 0) return false;
    sockaddr_can addr{};
    addr.can_family = AF_CAN;
    addr.can_ifindex = index;
    if (::bind(sock.fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0)
        return false;
    int event = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (event < 0) return false;
    p.fd = sock.fd;
    sock.fd = -1;
    p.wakeFd = event;
    return true;
}

void Bus::close() {
    auto& p = *m_impl;
    std::lock_guard<std::mutex> life(p.lifecycle);
    {
        std::lock_guard<std::mutex> lock(p.state);
        if (p.fd < 0) return;
        p.closing = true;
        p.wake();
    }
    p.stopAsync();
    std::unique_lock<std::mutex> lock(p.state);
    p.cv.wait(lock, [&]{ return !p.sync; });
    ::close(p.fd);
    ::close(p.wakeFd);
    p.fd = p.wakeFd = -1;
    p.closing = false;
}

bool Bus::send(const Frame& frame) {
    if (frame.dlc > CAN_MAX_DLEN || frame.error ||
        frame.id > (frame.extended ? CAN_EFF_MASK : CAN_SFF_MASK)) return false;
    can_frame raw{};
    raw.can_id = frame.id;
    if (frame.extended) raw.can_id |= CAN_EFF_FLAG;
    if (frame.remote) raw.can_id |= CAN_RTR_FLAG;
    raw.can_dlc = frame.dlc;
    if (!frame.remote) std::memcpy(raw.data, frame.data, frame.dlc);
    std::lock_guard<std::mutex> lock(m_impl->state);
    if (m_impl->fd < 0 || m_impl->closing) return false;
    ssize_t n;
    do { n = ::write(m_impl->fd, &raw, sizeof(raw)); }
    while (n < 0 && errno == EINTR);
    return n == sizeof(raw);
}

int Bus::Impl::receive(Frame& frame, int timeout) {
    using Clock = std::chrono::steady_clock;
    auto deadline = Clock::now() + std::chrono::milliseconds(timeout < 0 ? 0 : timeout);
    pollfd fds[2] = {{fd, POLLIN, 0}, {wakeFd, POLLIN, 0}};
    int remaining = timeout;
    for (;;) {
        int n = ::poll(fds, 2, remaining);
        if (n == 0) return -ETIMEDOUT;
        if (n < 0 && errno != EINTR) return -errno;
        if (n > 0) {
            if (fds[1].revents) return -ECANCELED;
            if (fds[0].revents & POLLNVAL) return -EBADF;
            if (fds[0].revents & POLLERR) {
                int code = 0;
                socklen_t len = sizeof(code);
                if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &code, &len) < 0) return -errno;
                if (code) return -code;
            }
            if (fds[0].revents & POLLHUP) return -ENETDOWN;
            if (fds[0].revents & POLLIN) {
                can_frame raw{};
                ssize_t bytes = ::read(fd, &raw, sizeof(raw));
                if (bytes == sizeof(raw)) {
                    if (raw.can_dlc > CAN_MAX_DLEN) return -EBADMSG;
                    frame = Frame{};
                    frame.extended = (raw.can_id & CAN_EFF_FLAG) != 0;
                    frame.remote = (raw.can_id & CAN_RTR_FLAG) != 0;
                    frame.error = (raw.can_id & CAN_ERR_FLAG) != 0;
                    frame.id = raw.can_id & (frame.error ? CAN_ERR_MASK :
                        (frame.extended ? CAN_EFF_MASK : CAN_SFF_MASK));
                    frame.dlc = raw.can_dlc;
                    if (!frame.remote) std::memcpy(frame.data, raw.data, frame.dlc);
                    return frame.dlc;
                }
                if (bytes >= 0) return -EBADMSG;
                if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)
                    return -errno;
            } else return -EIO;
        }
        if (timeout >= 0) {
            auto now = Clock::now();
            if (now >= deadline) return -ETIMEDOUT;
            remaining = static_cast<int>(std::chrono::duration_cast<
                std::chrono::milliseconds>(deadline - now).count());
            if (!remaining) remaining = 1;
        }
    }
}

int Bus::recv(Frame& frame, int timeout) {
    auto& p = *m_impl;
    if (timeout < -1) return -EINVAL;
    {
        std::lock_guard<std::mutex> lock(p.state);
        if (p.fd < 0 || p.closing) return -EBADF;
        if (p.sync || p.async) return -EBUSY;
        p.clearWake();
        p.sync = true;
    }
    int result = p.receive(frame, timeout);
    {
        std::lock_guard<std::mutex> lock(p.state);
        p.sync = false;
        p.cv.notify_all();
    }
    return result;
}

void Bus::Impl::loop() {
    for (;;) {
        { std::lock_guard<std::mutex> lock(state); if (!running) break; }
        Frame frame{};
        int result = receive(frame, -1);
        MessageCallback cb;
        {
            std::lock_guard<std::mutex> lock(state);
            if (!running || closing || result == -ECANCELED) break;
            cb = message;
        }
        if (result < 0) {
            report(result);
            std::unique_lock<std::mutex> lock(state);
            cv.wait_for(lock, std::chrono::milliseconds(100), [&]{ return !running; });
        } else if (cb) {
            try { cb(frame); } catch (...) { report(-EFAULT); }
        }
    }
}

// Caller holds lifecycle. Never call from a receive callback.
void Bus::Impl::stopAsync() {
    {
        std::lock_guard<std::mutex> lock(state);
        running = false;
        if (worker.joinable()) wake();
        cv.notify_all();
    }
    if (worker.joinable()) worker.join();
    std::lock_guard<std::mutex> lock(state);
    async = false;
    message = nullptr;
}

void Bus::onMessage(MessageCallback callback) {
    auto& p = *m_impl;
    std::lock_guard<std::mutex> life(p.lifecycle);
    if (!callback) { p.stopAsync(); return; }
    std::unique_lock<std::mutex> lock(p.state);
    if (p.fd < 0 || p.closing) return;
    if (p.async) { p.message = std::move(callback); return; }
    p.async = true;
    if (p.sync) {
        p.wake();
        p.cv.wait(lock, [&]{ return !p.sync; });
    }
    p.clearWake();
    p.message = std::move(callback);
    p.running = true;
    try { p.worker = std::thread([&p]{ p.loop(); }); }
    catch (...) {
        p.running = p.async = false;
        p.message = nullptr;
        // The public API is void; report startup failure through errno.
        errno = EAGAIN;
    }
}

void Bus::onError(ErrorCallback callback) {
    std::lock_guard<std::mutex> lock(m_impl->state);
    m_impl->error = std::move(callback);
}

bool Bus::setFilters(const std::vector<Filter>& filters) {
    std::vector<can_filter> raw;
    raw.reserve(filters.size());
    for (const auto& f : filters) raw.push_back(can_filter{f.id, f.mask});
    return m_impl->option(CAN_RAW_FILTER, raw.empty() ? nullptr : raw.data(),
                          raw.size() * sizeof(can_filter));
}
bool Bus::clearFilters() { return setFilters({{0, 0}}); }
bool Bus::setLoopback(bool enabled) {
    int value = enabled;
    return m_impl->option(CAN_RAW_LOOPBACK, &value, sizeof(value));
}
bool Bus::setReceiveOwnMessages(bool enabled) {
    int value = enabled;
    return m_impl->option(CAN_RAW_RECV_OWN_MSGS, &value, sizeof(value));
}

bool Bus::up() { return setLinkState(m_impl->interface, true); }
bool Bus::down() { return setLinkState(m_impl->interface, false); }
bool Bus::isUp() const {
    unsigned flags = 0; uint32_t bitrate = 0;
    return queryLink(m_impl->interface, flags, bitrate) && (flags & IFF_UP);
}
uint32_t Bus::getBitrate() const {
    unsigned flags = 0; uint32_t bitrate = 0;
    return queryLink(m_impl->interface, flags, bitrate) ? bitrate : 0;
}
bool Bus::setBitrate(uint32_t bitrate) {
    if (!bitrate) return false;
    unsigned flags = 0; uint32_t current = 0;
    if (!queryLink(m_impl->interface, flags, current) || (flags & IFF_UP)) return false;
    LinkRequest req{};
    if (!initLink(req, m_impl->interface, RTM_NEWLINK)) return false;
    auto* link = beginNest(req, IFLA_LINKINFO);
    const char kind[] = "can";
    if (!link || !addAttr(req, IFLA_INFO_KIND, kind, sizeof(kind))) return false;
    auto* data = beginNest(req, IFLA_INFO_DATA);
    can_bittiming timing{};
    timing.bitrate = bitrate;
    if (!data || !addAttr(req, IFLA_CAN_BITTIMING, &timing, sizeof(timing))) return false;
    endNest(req, data);
    endNest(req, link);
    return transact(req) == 0;
}

} //namespace CAN