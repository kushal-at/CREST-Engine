#include "matrix/networking/networking.hpp"
#include "matrix/core/clock.hpp"

#include <algorithm>
#include <cstring>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace Matrix::Networking {

namespace {

void writeU16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
}

void writeU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
}

std::uint16_t readU16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8u);
}

std::uint32_t readU32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) |
           (static_cast<std::uint32_t>(p[3]) << 24u);
}

} // namespace

NetworkPeer::NetworkPeer() = default;
NetworkPeer::~NetworkPeer() { close(); }

Result<void> NetworkPeer::bindUdp(std::uint16_t port) {
    close();
#if defined(_WIN32)
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return Result<void>::err(ErrorCode::PlatformFailure, "WSAStartup failed");
    }
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        WSACleanup();
        return Result<void>::err(ErrorCode::PlatformFailure, "UDP socket creation failed");
    }
    u_long nonBlocking = 1;
    (void)ioctlsocket(s, FIONBIO, &nonBlocking);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s);
        WSACleanup();
        return Result<void>::err(ErrorCode::PlatformFailure, "UDP bind failed");
    }
    int addrLen = sizeof(addr);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0) {
        boundPort_ = ntohs(addr.sin_port);
    } else {
        boundPort_ = port;
    }
    socketHandle_ = static_cast<std::uintptr_t>(s);
    return Result<void>::ok();
#else
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) {
        return Result<void>::err(ErrorCode::PlatformFailure, "UDP socket creation failed");
    }
    const int flags = fcntl(s, F_GETFL, 0);
    if (flags >= 0) {
        (void)fcntl(s, F_SETFL, flags | O_NONBLOCK);
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        ::close(s);
        return Result<void>::err(ErrorCode::PlatformFailure, "UDP bind failed");
    }
    socklen_t addrLen = sizeof(addr);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0) {
        boundPort_ = ntohs(addr.sin_port);
    } else {
        boundPort_ = port;
    }
    socketHandle_ = static_cast<std::uintptr_t>(s);
    return Result<void>::ok();
#endif
}

void NetworkPeer::close() noexcept {
    boundPort_ = 0;
#if defined(_WIN32)
    if (socketHandle_ != ~std::uintptr_t{0}) {
        closesocket(static_cast<SOCKET>(socketHandle_));
        socketHandle_ = ~std::uintptr_t{0};
        WSACleanup();
    }
#else
    if (socketHandle_ != ~std::uintptr_t{0}) {
        ::close(static_cast<int>(socketHandle_));
        socketHandle_ = ~std::uintptr_t{0};
    }
#endif
}

std::vector<std::uint8_t> NetworkPeer::encodePacket(const PacketHeader& header,
                                                    const std::uint8_t* payload,
                                                    std::size_t payloadSize) {
    const std::size_t clamped = std::min(payloadSize, kMaxPacketPayloadBytes);
    std::vector<std::uint8_t> out;
    out.reserve(15u + clamped);
    writeU32(out, kPacketMagic);
    writeU16(out, header.sequence);
    writeU16(out, header.ack);
    writeU32(out, header.ackBits);
    out.push_back(static_cast<std::uint8_t>(header.mode));
    writeU16(out, static_cast<std::uint16_t>(clamped));
    if (payload != nullptr && clamped > 0) {
        out.insert(out.end(), payload, payload + clamped);
    }
    return out;
}

Result<std::pair<PacketHeader, std::vector<std::uint8_t>>> NetworkPeer::decodePacket(
    const std::uint8_t* bytes, std::size_t sizeBytes) {
    if (bytes == nullptr || sizeBytes < 15u) {
        return Result<std::pair<PacketHeader, std::vector<std::uint8_t>>>::err(
            ErrorCode::IoFailure, "Truncated network packet");
    }
    PacketHeader h;
    h.magic = readU32(bytes);
    if (h.magic != kPacketMagic) {
        return Result<std::pair<PacketHeader, std::vector<std::uint8_t>>>::err(
            ErrorCode::InvalidArgument, "Invalid network packet magic");
    }
    h.sequence = readU16(bytes + 4);
    h.ack = readU16(bytes + 6);
    h.ackBits = readU32(bytes + 8);
    h.mode = (bytes[12] == 1u) ? DeliveryMode::Reliable : DeliveryMode::Unreliable;
    h.payloadSize = readU16(bytes + 13);
    if (h.payloadSize > kMaxPacketPayloadBytes || 15u + h.payloadSize != sizeBytes) {
        return Result<std::pair<PacketHeader, std::vector<std::uint8_t>>>::err(
            ErrorCode::InvalidArgument, "Malformed packet payload length");
    }
    std::vector<std::uint8_t> payload(bytes + 15u, bytes + sizeBytes);
    return Result<std::pair<PacketHeader, std::vector<std::uint8_t>>>::ok(
        {h, std::move(payload)});
}

bool NetworkPeer::shouldSimulateDrop() noexcept {
    if (sim_.packetLossRate <= 0.0f) {
        return false;
    }
    if (sim_.packetLossRate >= 1.0f) {
        return true;
    }
    rngState_ ^= rngState_ >> 12;
    rngState_ ^= rngState_ << 25;
    rngState_ ^= rngState_ >> 27;
    const std::uint64_t val = rngState_ * 0x2545F4914F6CDD1DULL;
    const float u01 = static_cast<float>((val >> 40) & 0xFFFFFFULL) / static_cast<float>(0x1000000ULL);
    return u01 < sim_.packetLossRate;
}

void NetworkPeer::deliverEncodedToInbox(std::vector<std::uint8_t> encoded, std::uint64_t nowNs) {
    if (sim_.latencyMs > 0.0f) {
        const std::uint64_t delayNs = static_cast<std::uint64_t>(static_cast<double>(sim_.latencyMs) * 1'000'000.0);
        delayedInbox_.push_back({nowNs + delayNs, std::move(encoded)});
    } else {
        inbox_.push_back(std::move(encoded));
    }
}

bool NetworkPeer::recordReceivedSeq(std::uint16_t seq) noexcept {
    if (!hasRemoteSeq_) {
        remoteSeq_ = seq;
        ackMask_ = 1u;
        hasRemoteSeq_ = true;
        return true;
    }
    const std::uint16_t fwdDiff = static_cast<std::uint16_t>(seq - remoteSeq_);
    if (fwdDiff != 0 && fwdDiff < 32768u) {
        ackMask_ = (fwdDiff < 32u) ? ((ackMask_ << fwdDiff) | 1u) : 1u;
        remoteSeq_ = seq;
        return true;
    }
    const std::uint16_t backDiff = static_cast<std::uint16_t>(remoteSeq_ - seq);
    if (backDiff < 32u) {
        const std::uint32_t bit = 1u << backDiff;
        const bool alreadySeen = (ackMask_ & bit) != 0u;
        ackMask_ |= bit;
        return !alreadySeen;
    }
    return false;
}

void NetworkPeer::processAck(std::uint16_t ack, std::uint32_t ackBits) {
    if (pendingReliable_.empty()) {
        return;
    }
    pendingReliable_.erase(
        std::remove_if(pendingReliable_.begin(), pendingReliable_.end(), [&](const UnackedPacket& up) {
            const std::uint16_t diff = static_cast<std::uint16_t>(ack - up.sequence);
            return diff < 32u && ((ackBits & (1u << diff)) != 0u);
        }),
        pendingReliable_.end());
}

Result<void> NetworkPeer::sendToLoopback(NetworkPeer& remote,
                                         DeliveryMode mode,
                                         const std::uint8_t* payload,
                                         std::size_t sizeBytes) {
    if (sizeBytes > kMaxPacketPayloadBytes) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Packet exceeds max payload size");
    }
    const std::uint64_t nowNs = Clock::nowNanoseconds();
    if (nowNs - rateWindowStartNs_ > 1'000'000'000ULL) {
        rateWindowStartNs_ = nowNs;
        packetsInWindow_ = 0;
    }
    if (++packetsInWindow_ > sim_.maxPacketsPerSecond) {
        ++stats_.packetsRateLimited;
        return Result<void>::err(ErrorCode::InvalidState, "Outbound rate limit exceeded");
    }

    PacketHeader hdr;
    hdr.sequence = nextSequence_++;
    hdr.ack = remoteSeq_;
    hdr.ackBits = ackMask_;
    hdr.mode = mode;
    hdr.payloadSize = static_cast<std::uint16_t>(sizeBytes);

    auto encoded = encodePacket(hdr, payload, sizeBytes);
    stats_.packetsSent += 1;
    stats_.bytesSent += encoded.size();

    if (mode == DeliveryMode::Reliable) {
        UnackedPacket up;
        up.sequence = hdr.sequence;
        up.lastRetryNs = nowNs;
        up.loopbackRemote = &remote;
        up.bytes = encoded;
        pendingReliable_.push_back(std::move(up));
    }

    if (shouldSimulateDrop()) {
        ++stats_.packetsDroppedSimulated;
        return Result<void>::ok();
    }

    remote.deliverEncodedToInbox(std::move(encoded), nowNs);
    return Result<void>::ok();
}

Result<void> NetworkPeer::sendUdp(const std::string& ipv4,
                                  std::uint16_t port,
                                  DeliveryMode mode,
                                  const std::uint8_t* payload,
                                  std::size_t sizeBytes) {
    if (socketHandle_ == ~std::uintptr_t{0}) {
        return Result<void>::err(ErrorCode::InvalidState, "UDP socket is not bound");
    }
    if (sizeBytes > kMaxPacketPayloadBytes) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Packet exceeds max payload size");
    }
    const std::uint64_t nowNs = Clock::nowNanoseconds();
    if (nowNs - rateWindowStartNs_ > 1'000'000'000ULL) {
        rateWindowStartNs_ = nowNs;
        packetsInWindow_ = 0;
    }
    if (++packetsInWindow_ > sim_.maxPacketsPerSecond) {
        ++stats_.packetsRateLimited;
        return Result<void>::err(ErrorCode::InvalidState, "Outbound rate limit exceeded");
    }

    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, ipv4.c_str(), &dst.sin_addr) != 1) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Invalid IPv4 address");
    }

    PacketHeader hdr;
    hdr.sequence = nextSequence_++;
    hdr.ack = remoteSeq_;
    hdr.ackBits = ackMask_;
    hdr.mode = mode;
    hdr.payloadSize = static_cast<std::uint16_t>(sizeBytes);

    auto encoded = encodePacket(hdr, payload, sizeBytes);
    if (mode == DeliveryMode::Reliable) {
        UnackedPacket up;
        up.sequence = hdr.sequence;
        up.lastRetryNs = nowNs;
        up.udpIp = ipv4;
        up.udpPort = port;
        up.bytes = encoded;
        pendingReliable_.push_back(std::move(up));
    }

    if (shouldSimulateDrop()) {
        ++stats_.packetsDroppedSimulated;
        return Result<void>::ok();
    }

#if defined(_WIN32)
    const int sent = sendto(static_cast<SOCKET>(socketHandle_),
                            reinterpret_cast<const char*>(encoded.data()),
                            static_cast<int>(encoded.size()),
                            0,
                            reinterpret_cast<const sockaddr*>(&dst),
                            sizeof(dst));
#else
    const ssize_t sent = sendto(static_cast<int>(socketHandle_),
                                encoded.data(),
                                encoded.size(),
                                0,
                                reinterpret_cast<const sockaddr*>(&dst),
                                sizeof(dst));
#endif
    if (sent < 0) {
        return Result<void>::err(ErrorCode::IoFailure, "UDP sendto failed");
    }
    stats_.packetsSent += 1;
    stats_.bytesSent += encoded.size();
    return Result<void>::ok();
}

std::size_t NetworkPeer::flushRetransmits(std::uint64_t retransmitTimeoutNs,
                                          std::uint32_t maxRetries) {
    if (pendingReliable_.empty()) {
        return 0;
    }
    const std::uint64_t nowNs = Clock::nowNanoseconds();
    std::size_t resent = 0;
    std::vector<UnackedPacket> remaining;
    remaining.reserve(pendingReliable_.size());

    for (auto& up : pendingReliable_) {
        const std::uint32_t shift = std::min<std::uint32_t>(up.retryCount, 5u);
        const std::uint64_t backoffNs = retransmitTimeoutNs << shift;
        if (nowNs - up.lastRetryNs < backoffNs) {
            remaining.push_back(std::move(up));
            continue;
        }
        if (up.retryCount >= maxRetries) {
            stats_.packetsExpired += 1;
            continue;
        }
        up.retryCount += 1;
        up.lastRetryNs = nowNs;
        if (up.loopbackRemote != nullptr) {
            up.loopbackRemote->deliverEncodedToInbox(up.bytes, nowNs);
            stats_.packetsRetransmitted += 1;
            stats_.packetsSent += 1;
            stats_.bytesSent += up.bytes.size();
            ++resent;
        } else if (socketHandle_ != ~std::uintptr_t{0} && !up.udpIp.empty()) {
            sockaddr_in dst{};
            dst.sin_family = AF_INET;
            dst.sin_port = htons(up.udpPort);
            if (inet_pton(AF_INET, up.udpIp.c_str(), &dst.sin_addr) == 1) {
#if defined(_WIN32)
                const int ok = sendto(static_cast<SOCKET>(socketHandle_),
                                      reinterpret_cast<const char*>(up.bytes.data()),
                                      static_cast<int>(up.bytes.size()),
                                      0,
                                      reinterpret_cast<const sockaddr*>(&dst),
                                      sizeof(dst));
#else
                const ssize_t ok = sendto(static_cast<int>(socketHandle_),
                                          up.bytes.data(),
                                          up.bytes.size(),
                                          0,
                                          reinterpret_cast<const sockaddr*>(&dst),
                                          sizeof(dst));
#endif
                if (ok >= 0) {
                    stats_.packetsRetransmitted += 1;
                    stats_.packetsSent += 1;
                    stats_.bytesSent += up.bytes.size();
                    ++resent;
                }
            }
        }
        remaining.push_back(std::move(up));
    }
    pendingReliable_ = std::move(remaining);
    return resent;
}

bool NetworkPeer::pollPacket(std::vector<std::uint8_t>& outPayload, PacketHeader* outHeader) {
    if (!delayedInbox_.empty()) {
        const std::uint64_t nowNs = Clock::nowNanoseconds();
        while (!delayedInbox_.empty() && nowNs >= delayedInbox_.front().deliverAtNs) {
            inbox_.push_back(std::move(delayedInbox_.front().bytes));
            delayedInbox_.pop_front();
        }
    }
    while (!inbox_.empty()) {
        auto raw = std::move(inbox_.front());
        inbox_.pop_front();
        auto decoded = decodePacket(raw.data(), raw.size());
        if (!decoded) {
            ++stats_.packetsDroppedMalformed;
            continue;
        }
        const auto& [hdr, payload] = decoded.value();
        processAck(hdr.ack, hdr.ackBits);
        if (!recordReceivedSeq(hdr.sequence) && hdr.mode == DeliveryMode::Reliable) {
            ++stats_.packetsDroppedDuplicate;
            continue;
        }
        stats_.packetsReceived += 1;
        stats_.bytesReceived += raw.size();
        if (outHeader != nullptr) {
            *outHeader = hdr;
        }
        outPayload = payload;
        return true;
    }
    return false;
}

bool NetworkPeer::pollUdp(std::vector<std::uint8_t>& outPayload,
                          PacketHeader* outHeader,
                          std::string* outSenderIp,
                          std::uint16_t* outSenderPort) {
    if (socketHandle_ == ~std::uintptr_t{0}) {
        return false;
    }
    std::uint8_t buf[1500]{};
    sockaddr_in src{};
#if defined(_WIN32)
    int srcLen = sizeof(src);
    const int n = recvfrom(static_cast<SOCKET>(socketHandle_),
                           reinterpret_cast<char*>(buf),
                           static_cast<int>(sizeof(buf)),
                           0,
                           reinterpret_cast<sockaddr*>(&src),
                           &srcLen);
#else
    socklen_t srcLen = sizeof(src);
    const ssize_t n = recvfrom(static_cast<int>(socketHandle_),
                               buf,
                               sizeof(buf),
                               0,
                               reinterpret_cast<sockaddr*>(&src),
                               &srcLen);
#endif
    if (n <= 0) {
        return false;
    }
    auto decoded = decodePacket(buf, static_cast<std::size_t>(n));
    if (!decoded) {
        ++stats_.packetsDroppedMalformed;
        return false;
    }
    const auto& [hdr, payload] = decoded.value();
    processAck(hdr.ack, hdr.ackBits);
    if (!recordReceivedSeq(hdr.sequence) && hdr.mode == DeliveryMode::Reliable) {
        ++stats_.packetsDroppedDuplicate;
        return false;
    }
    stats_.packetsReceived += 1;
    stats_.bytesReceived += static_cast<std::size_t>(n);
    if (outHeader != nullptr) {
        *outHeader = hdr;
    }
    if (outSenderIp != nullptr) {
        char ipBuf[INET_ADDRSTRLEN]{};
#if defined(_WIN32)
        inet_ntop(AF_INET, &src.sin_addr, ipBuf, sizeof(ipBuf));
#else
        inet_ntop(AF_INET, &src.sin_addr, ipBuf, static_cast<socklen_t>(sizeof(ipBuf)));
#endif
        *outSenderIp = ipBuf;
    }
    if (outSenderPort != nullptr) {
        *outSenderPort = ntohs(src.sin_port);
    }
    outPayload = payload;
    return true;
}

} // namespace Matrix::Networking
