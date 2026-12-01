#pragma once

#include "matrix/core/result.hpp"

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace Matrix::Networking {

inline constexpr std::uint32_t kPacketMagic = 0x4D584E54u; // "MXNT"
inline constexpr std::size_t kMaxPacketPayloadBytes = 1200u;

enum class DeliveryMode : std::uint8_t {
    Unreliable = 0,
    Reliable = 1
};

struct PacketHeader {
    std::uint32_t magic = kPacketMagic;
    std::uint16_t sequence = 0;
    std::uint16_t ack = 0;
    std::uint32_t ackBits = 0;
    DeliveryMode mode = DeliveryMode::Unreliable;
    std::uint16_t payloadSize = 0;
};

struct NetworkSimulationConfig {
    float packetLossRate = 0.0f;
    float latencyMs = 0.0f;
    std::uint32_t maxPacketsPerSecond = 240;
};

struct NetworkStats {
    std::uint64_t packetsSent = 0;
    std::uint64_t packetsReceived = 0;
    std::uint64_t packetsDroppedMalformed = 0;
    std::uint64_t packetsRateLimited = 0;
    std::uint64_t bytesSent = 0;
    std::uint64_t bytesReceived = 0;
    std::uint64_t packetsRetransmitted = 0;
    std::uint64_t packetsDroppedSimulated = 0;
    std::uint64_t packetsDroppedDuplicate = 0;
    std::uint64_t packetsExpired = 0;
};

/// Secure packet codec, reliable/unreliable sequencer, rate-limiter, and loopback/UDP transport.
class NetworkPeer {
public:
    NetworkPeer();
    ~NetworkPeer();

    NetworkPeer(const NetworkPeer&) = delete;
    NetworkPeer& operator=(const NetworkPeer&) = delete;

    Result<void> bindUdp(std::uint16_t port);
    [[nodiscard]] std::uint16_t boundPort() const noexcept { return boundPort_; }
    void close() noexcept;

    void setSimulation(const NetworkSimulationConfig& sim) noexcept { sim_ = sim; }

    [[nodiscard]] static std::vector<std::uint8_t> encodePacket(const PacketHeader& header,
                                                                const std::uint8_t* payload,
                                                                std::size_t payloadSize);
    [[nodiscard]] static Result<std::pair<PacketHeader, std::vector<std::uint8_t>>> decodePacket(
        const std::uint8_t* bytes, std::size_t sizeBytes);

    Result<void> sendToLoopback(NetworkPeer& remote,
                                DeliveryMode mode,
                                const std::uint8_t* payload,
                                std::size_t sizeBytes);
    Result<void> sendUdp(const std::string& ipv4,
                         std::uint16_t port,
                         DeliveryMode mode,
                         const std::uint8_t* payload,
                         std::size_t sizeBytes);
    bool pollPacket(std::vector<std::uint8_t>& outPayload, PacketHeader* outHeader = nullptr);
    bool pollUdp(std::vector<std::uint8_t>& outPayload,
                 PacketHeader* outHeader = nullptr,
                 std::string* outSenderIp = nullptr,
                 std::uint16_t* outSenderPort = nullptr);
    std::size_t flushRetransmits(std::uint64_t retransmitTimeoutNs = 50'000'000ULL,
                                 std::uint32_t maxRetries = 8u);
    [[nodiscard]] std::size_t pendingReliableCount() const noexcept { return pendingReliable_.size(); }

    [[nodiscard]] NetworkStats stats() const noexcept { return stats_; }

private:
    struct DelayedPacket {
        std::uint64_t deliverAtNs = 0;
        std::vector<std::uint8_t> bytes;
    };
    struct UnackedPacket {
        std::uint16_t sequence = 0;
        std::uint32_t retryCount = 0;
        std::uint64_t lastRetryNs = 0;
        NetworkPeer* loopbackRemote = nullptr;
        std::string udpIp;
        std::uint16_t udpPort = 0;
        std::vector<std::uint8_t> bytes;
    };

    void deliverEncodedToInbox(std::vector<std::uint8_t> encoded, std::uint64_t nowNs);
    void processAck(std::uint16_t ack, std::uint32_t ackBits);
    bool recordReceivedSeq(std::uint16_t seq) noexcept;
    [[nodiscard]] bool shouldSimulateDrop() noexcept;

    std::uintptr_t socketHandle_ = ~std::uintptr_t{0};
    std::uint16_t boundPort_ = 0;
    std::uint16_t nextSequence_ = 1;
    std::uint16_t remoteSeq_ = 0;
    std::uint32_t ackMask_ = 0;
    bool hasRemoteSeq_ = false;
    std::uint64_t rngState_ = 0x9E3779B97F4A7C15ULL;
    NetworkSimulationConfig sim_{};
    NetworkStats stats_{};
    std::deque<std::vector<std::uint8_t>> inbox_;
    std::deque<DelayedPacket> delayedInbox_;
    std::vector<UnackedPacket> pendingReliable_;
    std::uint64_t rateWindowStartNs_ = 0;
    std::uint32_t packetsInWindow_ = 0;
};

} // namespace Matrix::Networking
