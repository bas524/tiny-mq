#include "BrokerServer.h"
#include "Connection.h"
#include "Exchange.h"
#include "TextMessage.h"
#include "StompCodec.h"
#include "StompConnection.h"

#include <Poco/Exception.h>
#include <Poco/Environment.h>
#include <Poco/TemporaryFile.h>
#include <Poco/Net/NetException.h>
#include <Poco/Net/SocketAddress.h>
#include <Poco/Timespan.h>
#include <benchmark/benchmark.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <future>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>
#include <thread>
#if !defined(_WIN32)
#include <sys/resource.h>
#endif

namespace tiny_mq::internal {
void observeCommitPreparation(const std::function<void()>* observer);
}

namespace {

using namespace tiny_mq;
using namespace std::chrono_literals;
using namespace std::string_view_literals;
using Poco::Net::StreamSocket;

constexpr auto kWait = 2s;
constexpr std::size_t kBudget = 8192;
constexpr WireTime kAccept{1s};
constexpr auto kConnected = "CONNECTED\nversion:1.2\nheart-beat:0,0\n\n\0"sv;
constexpr auto kConnect = "CONNECT\naccept-version:1.2\nhost:localhost\n\n\0"sv;
constexpr auto kDisconnect = "DISCONNECT\nreceipt:s\n\n\0"sv;
constexpr auto kReceipt = "RECEIPT\nreceipt-id:s\n\n\0"sv;

std::span<const std::byte> bytes(std::string_view data) {
    return std::as_bytes(std::span(data.data(), data.size()));
}

std::string octets(std::span<const std::byte> data) {
    if (data.empty()) {
        return {};
    }
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}

std::vector<std::string> blocks(const WireResult& result) {
    std::vector<std::string> out;
    for (const auto& block : result.output) {
        out.push_back(octets(block));
    }
    return out;
}

std::string frame(std::string_view command, std::string_view headers = {},
                  std::string_view body = {}, std::string_view eol = "\n") {
    std::string result(command);
    result.append(eol).append(headers).append(eol).append(body).push_back('\0');
    return result;
}

std::string handshake(std::string_view headers = {}, std::string_view command = "CONNECT") {
    std::string all = "accept-version:1.2\nhost:localhost\n";
    return frame(command, all.append(headers));
}

std::string errorFrame(std::string_view code) {
    std::string headers = "message:";
    headers.append(code).append("\n");
    if (code == "version") {
        headers.append("version:1.2\n");
    }
    return frame("ERROR", headers);
}

std::string receipt(std::string_view id) {
    std::string headers = "receipt-id:";
    headers.append(id).append("\n");
    return frame("RECEIPT", headers);
}

WireLimits quietLimits() {
    WireLimits limits;
    limits.heartbeat_send = 0ms;
    limits.heartbeat_receive = 0ms;
    return limits;
}

std::optional<StreamSocket> connectPeer(std::uint16_t port) {
    try {
        StreamSocket peer;
        peer.connect(Poco::Net::SocketAddress("127.0.0.1", port), Poco::Timespan(2, 0));
        peer.setNoDelay(true);
        peer.setReceiveTimeout(Poco::Timespan(2, 0));
        peer.setSendTimeout(Poco::Timespan(2, 0));
        return peer;
    } catch (const Poco::Exception&) {
        return std::nullopt;
    }
}

bool writePeer(StreamSocket& peer, std::string_view data) {
    try {
        while (!data.empty()) {
            const int sent = peer.sendBytes(data.data(), static_cast<int>(data.size()));
            if (sent <= 0) {
                return false;
            }
            data.remove_prefix(static_cast<std::size_t>(sent));
        }
        return true;
    } catch (const Poco::Exception&) {
        return false;
    }
}

int readPeer(StreamSocket& peer, char* output, int capacity, WireTime deadline) {
    const auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(
        deadline - std::chrono::steady_clock::now());
    if (remaining <= 0us) {
        return -1;
    }
    try {
        if (!peer.poll(Poco::Timespan(remaining.count()), Poco::Net::Socket::SELECT_READ)) {
            return -1;
        }
        return peer.receiveBytes(output, capacity);
    } catch (const Poco::Net::ConnectionResetException&) {
        return 0;
    } catch (const Poco::Net::ConnectionAbortedException&) {
        return 0;
    } catch (const Poco::Exception&) {
        return -1;
    }
}

struct PeerRead {
    std::string data;
    bool closed = false;
};

PeerRead readClosed(StreamSocket& peer) {
    PeerRead result;
    const auto deadline = std::chrono::steady_clock::now() + kWait;
    std::array<char, 256> buffer{};
    while (result.data.size() < kBudget) {
        const int size = readPeer(peer, buffer.data(), static_cast<int>(buffer.size()), deadline);
        if (size <= 0) {
            result.closed = size == 0;
            return result;
        }
        result.data.append(buffer.data(), static_cast<std::size_t>(size));
    }
    return result;
}

std::optional<std::string> readExactly(StreamSocket& peer, std::size_t size) {
    const auto deadline = std::chrono::steady_clock::now() + kWait;
    std::string result(size, '\0');
    std::size_t offset = 0;
    while (offset < size) {
        const int count = readPeer(peer, result.data() + offset,
                                   static_cast<int>(size - offset), deadline);
        if (count <= 0) {
            return std::nullopt;
        }
        offset += static_cast<std::size_t>(count);
    }
    return result;
}

std::string readFrame(StreamSocket& peer) {
    const auto deadline = std::chrono::steady_clock::now() + kWait;
    std::string result;
    while (result.size() < kBudget) {
        char value{};
        if (readPeer(peer, &value, 1, deadline) != 1) {
            break;
        }
        result.push_back(value);
        if (value == '\0') {
            break;
        }
    }
    return result;
}

void expectConnected(std::string_view data, std::string_view heartbeat = "0,0",
                     bool framing = false) {
    EXPECT_TRUE(data.starts_with("CONNECTED\n")) << data;
    EXPECT_TRUE(data.ends_with("\n\n\0"sv)) << data;
    EXPECT_NE(data.find("\nversion:1.2\n"), std::string_view::npos) << data;
    std::string line = "\nheart-beat:";
    line.append(heartbeat).append("\n");
    EXPECT_NE(data.find(line), std::string_view::npos) << data;
    if (framing) {
        EXPECT_NE(data.find("\nx-tinymq-capabilities:framing-v1\n"), std::string_view::npos);
    } else {
        EXPECT_EQ(data.find("\nx-tinymq-capabilities:"), std::string_view::npos);
    }
    EXPECT_EQ(data.find("\nx-tinymq-required-capabilities:"), std::string_view::npos);
}

void expectClosed(StreamSocket& peer, std::string_view output) {
    const auto result = readClosed(peer);
    EXPECT_EQ(result.data, output);
    EXPECT_TRUE(result.closed) << "peer did not close within deadline";
}

void finishNeighbor(StreamSocket& peer) {
    ASSERT_TRUE(writePeer(peer, kDisconnect));
    expectClosed(peer, kReceipt);
}

void expectFailureWithNeighbor(std::uint16_t port, std::string_view input,
                               std::string_view error, bool afterHandshake = false) {
    auto neighbor = connectPeer(port);
    ASSERT_TRUE(neighbor.has_value());
    ASSERT_TRUE(writePeer(*neighbor, kConnect));
    ASSERT_NO_FATAL_FAILURE(expectConnected(readFrame(*neighbor)));
    auto peer = connectPeer(port);
    ASSERT_TRUE(peer.has_value());
    if (afterHandshake) {
        ASSERT_TRUE(writePeer(*peer, kConnect));
        ASSERT_NO_FATAL_FAILURE(expectConnected(readFrame(*peer)));
    }
    ASSERT_TRUE(writePeer(*peer, input));
    expectClosed(*peer, errorFrame(error));
    finishNeighbor(*neighbor);
}

class ManualClock {
public:
    WireTime now() const {
        const std::lock_guard lock(mutex_);
        ++samples_;
        sampled_.notify_all();
        return WireTime{ticks_};
    }

    void advance(std::chrono::milliseconds by, BrokerServer& server) {
        {
            const std::lock_guard lock(mutex_);
            ticks_ += by;
        }
        server.notifyClockChanged();
    }

    bool observeClockAtCurrentTime(BrokerServer& server) {
        std::unique_lock lock(mutex_);
        const auto before = samples_;
        lock.unlock();
        server.notifyClockChanged();
        lock.lock();
        return sampled_.wait_for(lock, kWait, [&] { return samples_ > before; });
    }

private:
    mutable std::mutex mutex_;
    mutable std::condition_variable sampled_;
    mutable std::size_t samples_ = 0;
    std::chrono::milliseconds ticks_{1000};
};

class ScriptedWriter {
public:
    void allow(std::size_t amount) {
        const std::lock_guard lock(mutex_);
        allowance_ = amount;
    }

    void fail(WireWriteResult value, bool throwInstead = false) {
        const std::lock_guard lock(mutex_);
        override_ = value;
        throw_ = throwInstead;
    }

    void clearFailure() {
        const std::lock_guard lock(mutex_);
        override_.reset();
        throw_ = false;
    }

    void capChunk(std::size_t limit) {
        const std::lock_guard lock(mutex_);
        writeCap_ = limit;
    }

    void watchInboundOnFirstWrite(std::size_t size) {
        const std::lock_guard lock(mutex_);
        pendingInbound_ = size;
    }

    bool waitFirstWrite() {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, kWait, [&] { return started_; });
    }

    bool waitInboundConsumed() {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, kWait, [&] { return inboundConsumed_; });
    }

    WireWriteResult write(StreamSocket& socket, std::span<const std::byte> data) {
        std::unique_lock lock(mutex_);
        if (!firstOffer_.has_value()) {
            firstOffer_ = octets(data);
        }
        descriptor_ = static_cast<std::uint64_t>(socket.impl()->sockfd());
        if (throw_) {
            throw std::runtime_error("scripted write exception");
        }
        if (override_.has_value()) {
            return *override_;
        }
        if (!started_) {
            started_ = true;
            changed_.notify_all();
            if (pendingInbound_ != 0) {
                const auto expected = pendingInbound_;
                lock.unlock();
                const bool arrived = socket.poll(Poco::Timespan(2, 0), Poco::Net::Socket::SELECT_READ) &&
                    socket.available() >= static_cast<int>(expected);
                lock.lock();
                inboundReady_ = arrived;
            }
        } else if (inboundReady_ && !inboundConsumed_ && socket.available() == 0) {
            inboundConsumed_ = true;
            changed_.notify_all();
        }
        WireWriteResult result{WireWriteStatus::would_block, 0};
        if (allowance_ != 0) {
            const auto n = static_cast<int>(std::min({allowance_, writeCap_, data.size()}));
            const int sent = socket.sendBytes(data.data(), n);
            if (sent > 0) {
                result = {WireWriteStatus::progress, static_cast<std::size_t>(sent)};
                if (allowance_ != std::numeric_limits<std::size_t>::max()) {
                    allowance_ -= result.bytes;
                }
            }
        }
        if (result.status == WireWriteStatus::would_block) {
            ++blocked_;
            lastBlocked_ = octets(data);
        }
        changed_.notify_all();
        return result;
    }

    bool waitBlocked(std::string_view suffix) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, kWait, [&] {
            return blocked_ > 0 && lastBlocked_ == suffix;
        });
    }

    std::optional<std::uint64_t> descriptor() const {
        const std::lock_guard lock(mutex_);
        return descriptor_;
    }

    std::optional<std::string> firstOffer() const {
        const std::lock_guard lock(mutex_);
        return firstOffer_;
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::size_t allowance_ = 0;
    std::size_t writeCap_ = std::numeric_limits<std::size_t>::max();
    std::size_t blocked_ = 0;
    std::size_t pendingInbound_ = 0;
    std::string lastBlocked_;
    std::optional<std::string> firstOffer_;
    std::optional<std::uint64_t> descriptor_;
    std::optional<WireWriteResult> override_;
    bool started_ = false;
    bool inboundReady_ = false;
    bool inboundConsumed_ = false;
    bool throw_ = false;
};

struct Protocol {
    explicit Protocol(WireLimits limits = quietLimits()) : connection(limits, kAccept) {}

    WireResult handle(WireEvent event, WireTime now = kAccept, std::size_t budget = kBudget) {
        return connection.handle({now, budget, event});
    }

    WireResult input(std::string_view data, WireTime now = kAccept,
                     std::size_t budget = kBudget) {
        return handle(WireBytes{bytes(data)}, now, budget);
    }

    void establish(WireTime now = kAccept) {
        const auto result = input(kConnect, now);
        ASSERT_EQ(blocks(result), std::vector<std::string>{std::string(kConnected)});
        ASSERT_EQ(result.close, WireClose::keep);
        const auto written = handle(WireWritten{kConnected.size()}, now);
        EXPECT_EQ(written.close, WireClose::keep);
    }

    StompConnection connection;
};

void expectResult(const WireResult& result, std::initializer_list<std::string> output,
                  WireClose close, std::optional<WireTime> deadline) {
    EXPECT_EQ(blocks(result), std::vector<std::string>(output));
    EXPECT_EQ(result.close, close);
    EXPECT_EQ(result.deadline, deadline);
}

void checkDecoded(const StompFrame& actual, const StompFrame& expected) {
    EXPECT_EQ(actual.command, expected.command);
    EXPECT_EQ(actual.headers, expected.headers);
    EXPECT_EQ(actual.body, expected.body);
}

std::vector<StompFrame> decodeChunks(const std::vector<std::string_view>& chunks,
                                    WireLimits limits = WireLimits{}) {
    StompCodec codec(limits);
    std::vector<StompFrame> result;
    for (const auto chunk : chunks) {
        codec.feed(bytes(chunk), [&](StompFrame&& item) { result.push_back(std::move(item)); });
    }
    return result;
}

void expectDecoderError(std::string_view input, std::string_view error, WireLimits limits = {}) {
    StompCodec codec(limits);
    std::size_t decoded = 0;
    std::string diagnostic;
    try {
        codec.feed(bytes(input), [&](StompFrame&&) { ++decoded; });
    } catch (const std::runtime_error& exception) {
        diagnostic = exception.what();
    }
    EXPECT_EQ(diagnostic, error);
    EXPECT_EQ(decoded, 0u);
}

std::vector<std::byte> owningBytes(std::string_view data) {
    const auto view = bytes(data);
    return {view.begin(), view.end()};
}

void checkDecoder() {
    const auto binary = "\xff\0a"sv;
    const std::string stream = frame("MESSAGE", "x:é\\r\\n\\c\\\\\r\nx:ignored\r\n"
        " space : padded \r\ncontent-length:3\r\n", binary, "\r\n") +
        "\n\r\n" + frame("CONNECTED", "literal:\\q\n");
    const std::vector<StompFrame> expected{
        {"MESSAGE", {{"x", "é\r\n:\\"}, {" space ", " padded "}, {"content-length", "3"}},
         owningBytes(binary)},
        {"CONNECTED", {{"literal", "\\q"}}, {}},
    };
    auto verify = [&](const std::vector<std::string_view>& chunks) {
        const auto decoded = decodeChunks(chunks);
        ASSERT_EQ(decoded.size(), expected.size());
        for (std::size_t index = 0; index < decoded.size(); ++index) {
            checkDecoded(decoded[index], expected[index]);
        }
    };
    const std::string_view data(stream);
    ASSERT_NO_FATAL_FAILURE(verify({data}));
    for (std::size_t cut = 0; cut <= data.size(); ++cut) {
        SCOPED_TRACE(cut);
        ASSERT_NO_FATAL_FAILURE(verify({data.substr(0, cut), data.substr(cut)}));
    }
    std::vector<std::string_view> singleOctets;
    for (std::size_t index = 0; index < data.size(); ++index) {
        singleOctets.push_back(data.substr(index, 1));
    }
    ASSERT_NO_FATAL_FAILURE(verify(singleOctets));

    const auto nulHeader = decodeChunks({frame("SEND", "a\0b:c\0d\n"sv)});
    ASSERT_EQ(nulHeader.size(), 1u);
    ASSERT_EQ(nulHeader.front().headers.size(), 1u);
    EXPECT_EQ(nulHeader.front().headers.front().first, "a\0b"sv);
    EXPECT_EQ(nulHeader.front().headers.front().second, "c\0d"sv);

    const auto escape = decodeChunks({handshake("passcode:p\\cq\n"),
                                      handshake("passcode:p\\cq\n", "STOMP")});
    ASSERT_EQ(escape.size(), 2u);
    ASSERT_EQ(escape[0].headers.size(), 3u);
    ASSERT_EQ(escape[1].headers.size(), 3u);
    EXPECT_EQ(escape[0].headers.back().second, "p\\cq");
    EXPECT_EQ(escape[1].headers.back().second, "p:q");

    for (const auto command : {"SEND", "MESSAGE", "ERROR"}) {
        const auto payload = "\xff\0abcde"sv;
        const auto decoded = decodeChunks({frame(command, "content-length:007\n", payload)});
        ASSERT_EQ(decoded.size(), 1u);
        EXPECT_EQ(decoded.front().body, owningBytes(payload));
    }
    {
        StompCodec codec(WireLimits{});
        int count = 0;
        auto sink = [&](StompFrame&&) { ++count; };
        codec.feed(bytes("SEND\ncontent-length:3\n\nab"sv), sink);
        codec.eof();
        EXPECT_EQ(count, 0);
    }
}

std::vector<std::string> invalidFrames() {
    std::vector<std::string> result{
        frame("STOMP", "x:\\q\n"), frame("STOMP", "x:x\\\n"),
        frame("STOMP", "x:\xc0\xaf\n"), frame("STOMP", "x:\xed\xa0\x80\n"),
        frame("STOMP", "x:\xc3\n"), frame("STOMP", "x:one\rtwo\n"),
        frame("STOMP", "no-delimiter\n"), frame("STO\0MP"sv),
        frame("SEND", "content-length:\n"), frame("SEND", "content-length:+1\n", "x"),
        frame("SEND", "content-length: 1\n", "x"), frame("SEND", "content-length:0\n", "x"),
    };
    for (const auto command : {"CONNECT", "STOMP", "DISCONNECT", "ACK", "SUBSCRIBE", "UNKNOWN"}) {
        result.push_back(frame(command, {}, "x"));
        result.push_back(frame(command, "content-length:1\n", "x"));
    }
    return result;
}

void checkConfiguredLimits() {
    const WireLimits defaults;
    EXPECT_EQ(defaults.frame_bytes, 1048576u);
    EXPECT_EQ(defaults.header_bytes, 8192u);
    EXPECT_EQ(defaults.header_count, 64u);
    EXPECT_EQ(defaults.handshake, 5000ms);
    EXPECT_EQ(defaults.output_bytes, 1056768u);
    EXPECT_EQ(defaults.flush, 1000ms);
    EXPECT_EQ(defaults.heartbeat_send, 10000ms);
    EXPECT_EQ(defaults.heartbeat_receive, 10000ms);

    auto invalid = [&](auto member, auto value) {
        WireLimits limits;
        limits.*member = value;
        EXPECT_THROW({ BrokerServer server(limits); }, Poco::InvalidArgumentException);
        EXPECT_THROW({ BrokerServer server(limits, BrokerServer::productionDependencies()); },
                     Poco::InvalidArgumentException);
    };
    for (auto member : {&WireLimits::frame_bytes, &WireLimits::header_bytes,
                        &WireLimits::header_count, &WireLimits::output_bytes}) {
        invalid(member, std::size_t{0});
    }
    for (auto member : {&WireLimits::handshake, &WireLimits::flush}) {
        invalid(member, 0ms);
        invalid(member, -1ms);
    }
    invalid(&WireLimits::heartbeat_send, -1ms);
    invalid(&WireLimits::heartbeat_receive, -1ms);
    using WideTicks = std::chrono::duration<long double, std::chrono::steady_clock::period>;
    const auto maxMs = std::chrono::milliseconds::max();
    const auto maxSteady = WideTicks(std::chrono::steady_clock::duration::max()).count();
    // Use a value known not to fit before attempting any integral conversion.
    const auto ticks = WideTicks(maxMs).count();
    if (ticks > maxSteady) {
        for (auto member : {&WireLimits::handshake, &WireLimits::flush, &WireLimits::heartbeat_send}) {
            invalid(member, maxMs);
        }
    }
    if (2 * ticks > maxSteady) {
        invalid(&WireLimits::heartbeat_receive, maxMs);
    }
    EXPECT_NO_THROW({ BrokerServer server(quietLimits()); });
    EXPECT_NO_THROW({
        BrokerServer server(quietLimits(), BrokerServer::productionDependencies());
    });
}

void checkReceiptBudgets() {
    const auto end = kAccept + quietLimits().handshake;
    const std::string connected(kConnected);
    for (auto command : {"CONNECT", "STOMP"}) {
        for (std::size_t budget : {62u, 61u}) {
            SCOPED_TRACE(command);
            SCOPED_TRACE(budget);
            Protocol protocol;
            const auto result = protocol.input(handshake("receipt:r\n", command), kAccept, budget);
            if (budget == 62) {
                expectResult(result, {connected, receipt("r")}, WireClose::keep, end);
            } else {
                expectResult(result, {}, WireClose::immediate, std::nullopt);
            }
        }
    }
    for (std::size_t budget : {85u, 84u}) {
        Protocol protocol;
        const auto input = handshake("receipt:r\n") + std::string(kDisconnect);
        const auto result = protocol.input(input, kAccept, budget);
        if (budget == 85) {
            expectResult(result, {connected, receipt("r"), std::string(kReceipt)},
                         WireClose::after_flush, end);
        } else {
            expectResult(result, {}, WireClose::immediate, std::nullopt);
        }
    }
    Protocol receiptOnlyInHandshake;
    expectResult(receiptOnlyInHandshake.input(handshake("receipt:r\n") + frame("DISCONNECT")),
                 {connected, receipt("r")}, WireClose::after_flush, end);

    const auto escaping = "X\\r\\n\\c\\\\é"sv;
    const auto nul = "a\0b"sv;
    for (const auto id : {escaping, nul}) {
        const auto expected = receipt(id);
        ASSERT_EQ(expected.size(), id == escaping ? 33u : 25u);
        for (const auto budget : {expected.size(), expected.size() - 1}) {
            Protocol protocol;
            ASSERT_NO_FATAL_FAILURE(protocol.establish());
            const auto input = frame("DISCONNECT", std::string("receipt:").append(id).append("\n"));
            const auto result = protocol.input(input, kAccept, budget);
            if (budget == expected.size()) {
                expectResult(result, {expected}, WireClose::after_flush, std::nullopt);
            } else {
                expectResult(result, {}, WireClose::immediate, std::nullopt);
            }
        }
    }
    for (const std::string& finishing : {std::string(kDisconnect), frame("DISCONNECT", "bad-header\n")}) {
        for (const auto tail : {kConnect, "\0not-a-frame\n"sv}) {
            Protocol baseline;
            Protocol coalesced;
            ASSERT_NO_FATAL_FAILURE(baseline.establish());
            ASSERT_NO_FATAL_FAILURE(coalesced.establish());
            const auto expected = baseline.input(finishing);
            const auto actual = coalesced.input(finishing + std::string(tail));
            const bool disconnect = finishing == kDisconnect;
            expectResult(expected, {disconnect ? std::string(kReceipt) : errorFrame("syntax")},
                         WireClose::after_flush, std::nullopt);
            EXPECT_EQ(blocks(actual), blocks(expected));
            EXPECT_EQ(actual.close, expected.close);
            EXPECT_EQ(actual.deadline, expected.deadline);
        }
    }
}

void checkHandshakeErrors(std::uint16_t port) {
    using Entry = std::pair<std::string, std::string_view>;
    const std::vector<Entry> cases{
        {frame("CONNECT", "host:localhost\n"), "version"},
        {frame("CONNECT", "accept-version:1.0,1.1\nhost:localhost\nreceipt:inbound-only\n"), "version"},
        {frame("CONNECT", "accept-version:\nhost:localhost\n"), "syntax"},
        {frame("CONNECT", "accept-version:1.1,,1.2\nhost:localhost\n"), "syntax"},
        {frame("CONNECT", "accept-version:1.2,\nhost:localhost\n"), "syntax"},
        {frame("CONNECT", "accept-version: 1.2\nhost:localhost\n"), "syntax"},
        {frame("CONNECT", "accept-version:1.2\n"), "syntax"},
        {frame("CONNECT", "accept-version:1.2\nhost:\n"), "syntax"},
        {handshake("heart-beat:20, 30\n"), "syntax"},
        {handshake("heart-beat:99999999999999999999999999,0\n"), "syntax"},
        {handshake("x-tinymq-capabilities:\n"), "capability"},
        {handshake("x-tinymq-required-capabilities:\n"), "capability"},
        {handshake("x-tinymq-capabilities:framing-v1,framing-v1\n"), "capability"},
        {handshake("x-tinymq-capabilities:framing-v1, optional\n"), "capability"},
        {handshake("x-tinymq-capabilities:framing-v1,\n"), "capability"},
        {handshake("x-tinymq-capabilities:unknown\nx-tinymq-required-capabilities:unknown\n"), "capability"},
        {handshake("x-tinymq-capabilities:unknown\nx-tinymq-required-capabilities:framing-v1\n"), "capability"},
        {handshake("x-unrecognized:\\q\n", "STOMP"), "syntax"},
        {frame("SEND"), "unsupported-command"},
    };
    for (const auto& [input, code] : cases) {
        SCOPED_TRACE(input);
        ASSERT_NO_FATAL_FAILURE(expectFailureWithNeighbor(port, input, code));
    }
    for (const auto command : {"SEND", "SUBSCRIBE", "UNSUBSCRIBE", "ACK", "NACK", "BEGIN", "COMMIT",
                               "ABORT", "CONNECT", "STOMP", "MESSAGE", "RECEIPT", "ERROR", "UNKNOWN"}) {
        SCOPED_TRACE(command);
        ASSERT_NO_FATAL_FAILURE(expectFailureWithNeighbor(port, frame(command),
                                                           "unsupported-command", true));
    }
    ASSERT_NO_FATAL_FAILURE(expectFailureWithNeighbor(port, frame("ACK", "content-length:0\n"),
                                                       "unsupported-command", true));
    for (const auto& input : invalidFrames()) {
        SCOPED_TRACE(input);
        expectDecoderError(input, "syntax");
        ASSERT_NO_FATAL_FAILURE(expectFailureWithNeighbor(port, input, "syntax", true));
    }
}

void checkPositivePeers(std::uint16_t port) {
    for (const auto command : {"CONNECT", "STOMP"}) {
        SCOPED_TRACE(command);
        const bool crlf = std::string_view(command) == "STOMP";
        const auto headers = crlf ? "accept-version:1.2,2.0\r\nhost:localhost\r\n"
                                  : "accept-version:1.1,1.2\nhost:localhost\n";
        const auto input = frame(command, headers, {}, crlf ? "\r\n" : "\n");
        auto peer = connectPeer(port);
        ASSERT_TRUE(peer.has_value());
        ASSERT_TRUE(writePeer(*peer, input));
        const auto normal = readFrame(*peer);
        ASSERT_TRUE(normal.starts_with("CONNECTED\n")) << normal;
        expectConnected(normal);
        finishNeighbor(*peer);

        peer = connectPeer(port);
        ASSERT_TRUE(peer.has_value());
        ASSERT_TRUE(writePeer(*peer, handshake("login:synthetic-user\npasscode:p\\cq\nx-unknown:hidden\n",
                                              command)));
        EXPECT_EQ(readFrame(*peer), normal);
        finishNeighbor(*peer);

        for (const auto handshakeId : {"r", ""}) {
            peer = connectPeer(port);
            ASSERT_TRUE(peer.has_value());
            ASSERT_TRUE(writePeer(*peer, handshake(std::string("receipt:").append(handshakeId).append("\n"),
                                                  command)));
            EXPECT_EQ(readFrame(*peer), normal);
            EXPECT_EQ(readFrame(*peer), receipt(handshakeId));
            ASSERT_TRUE(writePeer(*peer, frame("DISCONNECT", "receipt:\n")));
            expectClosed(*peer, receipt(""));
        }
    }
    for (bool required : {false, true}) {
        auto peer = connectPeer(port);
        ASSERT_TRUE(peer.has_value());
        ASSERT_TRUE(writePeer(*peer, handshake(required
            ? "x-tinymq-capabilities:framing-v1,optional\nx-tinymq-required-capabilities:framing-v1\n"
            : "x-tinymq-capabilities:optional\n")));
        expectConnected(readFrame(*peer), "0,0", required);
        finishNeighbor(*peer);
    }
    auto peer = connectPeer(port);
    ASSERT_TRUE(peer.has_value());
    ASSERT_TRUE(writePeer(*peer, std::string(kConnect) + std::string(kDisconnect)));
    expectClosed(*peer, std::string(kConnected) + std::string(kReceipt));
    for (const auto id : {"X\\r\\n\\c\\\\é"sv, "a\0b"sv}) {
        peer = connectPeer(port);
        ASSERT_TRUE(peer.has_value());
        ASSERT_TRUE(writePeer(*peer, kConnect));
        EXPECT_EQ(readFrame(*peer), kConnected);
        ASSERT_TRUE(writePeer(*peer, frame("DISCONNECT", std::string("receipt:").append(id).append("\n"))));
        expectClosed(*peer, receipt(id));
    }

    peer = connectPeer(port);
    ASSERT_TRUE(peer.has_value());
    ASSERT_TRUE(writePeer(*peer, "CONNECT\naccept-version:1.2\nhost:localhost\n\n"sv));
    peer->shutdownSend();
    expectClosed(*peer, {});
}

void checkFrameLimits() {
    WireLimits limits = quietLimits();
    limits.frame_bytes = 64;
    const auto atLimit = frame("SEND", "content-length:39\n", std::string(39, 'x'));
    ASSERT_EQ(atLimit.size(), 64u);
    const auto decoded = decodeChunks({atLimit}, limits);
    ASSERT_EQ(decoded.size(), 1u);
    EXPECT_EQ(decoded.front().body, owningBytes(std::string(39, 'x')));

    const auto legalAtLimit = handshake(std::string("x:").append(64 - kConnect.size() - 3, 'a').append("\n"));
    BrokerServer byteLimited(limits);
    const auto bytePort = byteLimited.startLoopback();
    auto peer = connectPeer(bytePort);
    ASSERT_TRUE(peer.has_value());
    ASSERT_EQ(legalAtLimit.size(), 64u);
    ASSERT_TRUE(writePeer(*peer, legalAtLimit));
    EXPECT_EQ(readFrame(*peer), kConnected);
    finishNeighbor(*peer);
    const auto aboveLimit = handshake(std::string("x:").append(65 - kConnect.size() - 3, 'a').append("\n"));
    expectFailureWithNeighbor(bytePort, aboveLimit, "limit");
    expectFailureWithNeighbor(bytePort, "SEND\ncontent-length:40\n\n", "limit", true);
    expectFailureWithNeighbor(bytePort, frame("SEND", "content-length:1\n", "ab"), "syntax", true);
    byteLimited.stop();

    limits.frame_bytes = 256;
    limits.header_bytes = 18;  // accept-version:1.2 occupies 18 octets.
    limits.header_count = 3;
    BrokerServer headerLimited(limits);
    const auto headerPort = headerLimited.startLoopback();
    peer = connectPeer(headerPort);
    ASSERT_TRUE(peer.has_value());
    ASSERT_TRUE(writePeer(*peer, handshake("x:" + std::string(16, 'a') + "\n")));
    EXPECT_EQ(readFrame(*peer), kConnected);
    finishNeighbor(*peer);
    expectFailureWithNeighbor(headerPort, handshake("x:" + std::string(17, 'a') + "\n"), "limit");
    expectFailureWithNeighbor(headerPort, handshake("x:a\nx:b\n"), "limit");
    headerLimited.stop();

    limits.header_bytes = 128;
    const auto overflow = std::to_string(std::numeric_limits<std::size_t>::max()) + "0";
    BrokerServer largeLength(limits);
    const auto port = largeLength.startLoopback();
    expectFailureWithNeighbor(port, "SEND\ncontent-length:" + overflow + "\n\n", "limit", true);
    expectFailureWithNeighbor(port, "SEND\ncontent-length:" + overflow + "X\n\n", "syntax", true);
}

void checkDirectHeartbeat() {
    WireLimits limits;
    limits.heartbeat_send = 10ms;
    limits.heartbeat_receive = 40ms;
    limits.handshake = 200ms;
    const auto end = kAccept + limits.handshake;
    const auto start = kAccept + 15ms;
    const auto connected = frame("CONNECTED", "version:1.2\nheart-beat:10,40\n");
    const auto input = handshake("heart-beat:20,30\n");
    for (const auto at : {end - 1ms, end, end + 1ms}) {
        Protocol protocol(limits);
        expectResult(protocol.handle(WireTimer{}), {}, WireClose::keep, end);
        expectResult(protocol.input(input, kAccept + 5ms), {connected}, WireClose::keep, end);
        const auto result = protocol.handle(WireWritten{connected.size()}, at);
        if (at < end) {
            expectResult(result, {}, WireClose::keep, at + 30ms);
        } else {
            expectResult(result, {}, WireClose::immediate, std::nullopt);
        }
    }
    Protocol protocol(limits);
    expectResult(protocol.input(input, kAccept + 5ms), {connected}, WireClose::keep, end);
    expectResult(protocol.handle(WireWritten{connected.size() - 1}, start - 1ms),
                 {}, WireClose::keep, end);
    expectResult(protocol.handle(WireWritten{1}, start), {}, WireClose::keep, start + 30ms);
    expectResult(protocol.handle(WireTimer{}, start + 29ms), {}, WireClose::keep, start + 30ms);
    expectResult(protocol.handle(WireTimer{}, start + 30ms), {"\n"}, WireClose::keep, start + 80ms);
    expectResult(protocol.handle(WireTimer{}, start + 40ms), {}, WireClose::keep, start + 80ms);
    expectResult(protocol.handle(WireWritten{1}, start + 50ms), {}, WireClose::keep, start + 80ms);
    expectResult(protocol.input("\r\n"sv, start + 80ms), {"\n"}, WireClose::keep, start + 160ms);
    expectResult(protocol.handle(WireTimer{}, start + 160ms),
                 {errorFrame("heartbeat-timeout")}, WireClose::after_flush, std::nullopt);

    const auto exactTie = handshake("heart-beat:20,80\n");
    Protocol tie(limits);
    expectResult(tie.input(exactTie), {connected}, WireClose::keep, end);
    expectResult(tie.handle(WireWritten{connected.size()}, start), {}, WireClose::keep, start + 80ms);
    expectResult(tie.handle(WireTimer{}, start + 80ms),
                 {errorFrame("heartbeat-timeout")}, WireClose::after_flush, std::nullopt);
    for (const auto header : {""sv, "heart-beat:0,0\n"sv, "heart-beat:0,30\n"sv,
                              "heart-beat:20,0\n"sv}) {
        Protocol disabled(limits);
        expectResult(disabled.input(handshake(header)), {connected}, WireClose::keep, end);
        std::optional<WireTime> deadline;
        if (header == "heart-beat:0,30\n") {
            deadline = start + 30ms;
        } else if (header == "heart-beat:20,0\n") {
            deadline = start + 80ms;
        }
        expectResult(disabled.handle(WireWritten{connected.size()}, start), {}, WireClose::keep, deadline);
    }
    Protocol unfinished(limits);
    expectResult(unfinished.input("CONNECT\n"), {}, WireClose::keep, end);
    expectResult(unfinished.input("accept-version:1.2\nhost:localhost\n\n\0"sv, end),
                 {errorFrame("handshake-timeout")}, WireClose::after_flush, std::nullopt);
    Protocol pending(limits);
    expectResult(pending.input(input), {connected}, WireClose::keep, end);
    expectResult(pending.input(frame("DISCONNECT", "invalid-header\n"), kAccept + 1ms),
                 {errorFrame("syntax")}, WireClose::after_flush, end);
}

enum class DrainOutcome { complete, handshakeDeadline, flushDeadline };

void checkTcpDeadlines() {
    const auto fakeConnect = handshake("heart-beat:020,030\n");
    WireLimits heartbeatLimits;
    heartbeatLimits.heartbeat_send = 10ms;
    heartbeatLimits.heartbeat_receive = 40ms;
    {
        ManualClock clock;
        auto dependencies = BrokerServer::productionDependencies();
        dependencies.clock = [&] { return clock.now(); };
        BrokerServer server(heartbeatLimits, dependencies);
        const auto port = server.startLoopback();
        auto neighbor = connectPeer(port);
        ASSERT_TRUE(neighbor.has_value());
        ASSERT_TRUE(writePeer(*neighbor, kConnect));
        expectConnected(readFrame(*neighbor), "10,40");
        for (const auto& input : {handshake("heart-beat:20,30\n"), fakeConnect}) {
            auto peer = connectPeer(port);
            ASSERT_TRUE(peer.has_value());
            ASSERT_TRUE(writePeer(*peer, input));
            expectConnected(readFrame(*peer), "10,40");
            ASSERT_TRUE(clock.observeClockAtCurrentTime(server));
            clock.advance(30ms, server);
            EXPECT_EQ(readExactly(*peer, 1), std::optional<std::string>{"\n"});
            ASSERT_TRUE(clock.observeClockAtCurrentTime(server));
            clock.advance(50ms, server);
            expectClosed(*peer, errorFrame("heartbeat-timeout"));
        }
        finishNeighbor(*neighbor);
    }
    for (const auto prefix : {0u, 7u}) {
        ManualClock clock;
        ScriptedWriter writer;
        auto dependencies = BrokerServer::productionDependencies();
        dependencies.clock = [&] { return clock.now(); };
        dependencies.writer = [&](auto& socket, auto data) { return writer.write(socket, data); };
        BrokerServer server(quietLimits(), dependencies);
        const auto port = server.startLoopback();
        writer.allow(std::numeric_limits<std::size_t>::max());
        auto neighbor = connectPeer(port);
        ASSERT_TRUE(neighbor.has_value());
        ASSERT_TRUE(writePeer(*neighbor, kConnect));
        EXPECT_EQ(readFrame(*neighbor), kConnected);
        writer.allow(prefix);
        auto peer = connectPeer(port);
        ASSERT_TRUE(peer.has_value());
        ASSERT_TRUE(writePeer(*peer, kConnect));
        ASSERT_TRUE(writer.waitBlocked(kConnected.substr(prefix)));
        clock.advance(quietLimits().handshake, server);
        expectClosed(*peer, kConnected.substr(0, prefix));
        writer.allow(std::numeric_limits<std::size_t>::max());
        server.notifyClockChanged();
        finishNeighbor(*neighbor);
    }
    {
        ManualClock clock;
        ScriptedWriter writer;
        auto dependencies = BrokerServer::productionDependencies();
        dependencies.clock = [&] { return clock.now(); };
        dependencies.writer = [&](auto& socket, auto data) { return writer.write(socket, data); };
        BrokerServer server(quietLimits(), dependencies);
        auto peer = connectPeer(server.startLoopback());
        ASSERT_TRUE(peer.has_value());
        ASSERT_TRUE(writePeer(*peer, handshake("receipt:r\n") + frame("DISCONNECT")));
        ASSERT_TRUE(writer.waitBlocked(kConnected));
        writer.allow(std::numeric_limits<std::size_t>::max());
        server.notifyClockChanged();
        expectClosed(*peer, std::string(kConnected) + receipt("r"));
    }
    for (auto outcome : {DrainOutcome::complete, DrainOutcome::handshakeDeadline, DrainOutcome::flushDeadline}) {
        // Waiting until the actual ERROR reaches the writer observes the transition into drain.
        WireLimits limits = quietLimits();
        limits.handshake = 100ms;
        limits.flush = outcome == DrainOutcome::flushDeadline ? 40ms : 200ms;
        ManualClock clock;
        ScriptedWriter writer;
        const auto broken = frame("DISCONNECT", "invalid-header\n");
        writer.watchInboundOnFirstWrite(broken.size());
        auto dependencies = BrokerServer::productionDependencies();
        dependencies.clock = [&] { return clock.now(); };
        dependencies.writer = [&](auto& socket, auto data) { return writer.write(socket, data); };
        BrokerServer server(limits, dependencies);
        auto peer = connectPeer(server.startLoopback());
        ASSERT_TRUE(peer.has_value());
        ASSERT_TRUE(writePeer(*peer, kConnect));
        ASSERT_TRUE(writer.waitFirstWrite());
        ASSERT_TRUE(writePeer(*peer, broken));
        ASSERT_TRUE(writer.waitInboundConsumed());
        if (outcome == DrainOutcome::complete) {
            writer.allow(std::numeric_limits<std::size_t>::max());
            server.notifyClockChanged();
            expectClosed(*peer, std::string(kConnected) + errorFrame("syntax"));
        } else {
            writer.allow(kConnected.size());
            server.notifyClockChanged();
            ASSERT_TRUE(writer.waitBlocked(errorFrame("syntax")));
            clock.advance(std::min(limits.handshake, limits.flush), server);
            expectClosed(*peer, kConnected);
        }
    }
}

void checkExpiredErrorDrain() {
    for (const bool heartbeat : {false, true}) {
        for (const bool flushExpires : {false, true}) {
            WireLimits limits = quietLimits();
            limits.handshake = 100ms;
            limits.flush = 40ms;
            limits.heartbeat_receive = 40ms;
            ManualClock clock;
            ScriptedWriter writer;
            auto dependencies = BrokerServer::productionDependencies();
            dependencies.clock = [&] { return clock.now(); };
            std::promise<void> accepted;
            auto protocolReady = accepted.get_future();
            const auto factory = dependencies.factory;
            dependencies.factory = [&](const WireLimits& wireLimits, WireTime now) {
                auto protocol = factory(wireLimits, now);
                accepted.set_value();
                return protocol;
            };
            dependencies.writer = [&](auto& socket, auto data) { return writer.write(socket, data); };
            BrokerServer server(limits, dependencies);
            auto peer = connectPeer(server.startLoopback());
            ASSERT_TRUE(peer.has_value());
            const auto error = errorFrame(heartbeat ? "heartbeat-timeout" : "handshake-timeout");
            if (heartbeat) {
                writer.allow(frame("CONNECTED", "version:1.2\nheart-beat:0,40\n").size());
                ASSERT_TRUE(writePeer(*peer, handshake("heart-beat:20,0\n")));
                expectConnected(readFrame(*peer), "0,40");
            } else {
                ASSERT_TRUE(writePeer(*peer, "CONNECT\n"));
            }
            // A clock sample alone can come from the reactor before accept.
            ASSERT_EQ(protocolReady.wait_for(kWait), std::future_status::ready);
            ASSERT_TRUE(clock.observeClockAtCurrentTime(server));
            clock.advance(heartbeat ? 80ms : limits.handshake, server);
            ASSERT_TRUE(writer.waitBlocked(error));
            if (flushExpires) {
                clock.advance(limits.flush, server);
                expectClosed(*peer, {});
            } else {
                writer.allow(std::numeric_limits<std::size_t>::max());
                server.notifyClockChanged();
                expectClosed(*peer, error);
            }
        }
    }
}

enum class BoundaryEventKind { bytes, timer, eof, failure, stop, written };

struct BoundaryEvent {
    BoundaryEventKind kind = BoundaryEventKind::timer;
    WireTime timestamp{};
    std::size_t budget = 0;
    std::string data;
    std::size_t written = 0;
    std::optional<WireFailureKind> failure;
};

struct ConnectionLog {
    WireTime accepted{};
    WireLimits limits;
    std::vector<BoundaryEvent> events;
    int destroyed = 0;
};

class BoundaryJournal {
public:
    std::size_t created(const WireLimits& limits, WireTime now) {
        const std::lock_guard lock(mutex_);
        records_.push_back({now, limits, {}, 0});
        changed_.notify_all();
        return records_.size() - 1;
    }

    void observed(std::size_t index, BoundaryEvent event) {
        const std::lock_guard lock(mutex_);
        records_[index].events.push_back(std::move(event));
        changed_.notify_all();
    }

    void destroyed(std::size_t index) {
        const std::lock_guard lock(mutex_);
        ++records_[index].destroyed;
        changed_.notify_all();
    }

    bool waitCreated(std::size_t count) {
        const auto deadline = std::chrono::steady_clock::now() + kWait;
        std::unique_lock lock(mutex_);
        return changed_.wait_until(lock, deadline, [&] { return records_.size() >= count; });
    }

    template<class Predicate>
    bool wait(std::size_t index, Predicate predicate) {
        const auto deadline = std::chrono::steady_clock::now() + kWait;
        std::unique_lock lock(mutex_);
        return changed_.wait_until(lock, deadline, [&] {
            return records_.size() > index && predicate(records_[index]);
        });
    }

    ConnectionLog record(std::size_t index) const {
        const std::lock_guard lock(mutex_);
        return records_.at(index);
    }

    std::size_t count() const {
        const std::lock_guard lock(mutex_);
        return records_.size();
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<ConnectionLog> records_;
};

bool hasEvent(const ConnectionLog& log, BoundaryEventKind kind, std::string_view data = {}) {
    return std::any_of(log.events.begin(), log.events.end(), [&](const BoundaryEvent& event) {
        return event.kind == kind && (data.empty() || event.data == data);
    });
}

std::size_t eventCount(const ConnectionLog& log, BoundaryEventKind kind) {
    return static_cast<std::size_t>(std::count_if(log.events.begin(), log.events.end(),
        [&](const BoundaryEvent& event) { return event.kind == kind; }));
}

WireResult boundaryOutput(std::initializer_list<std::string_view> output,
                          WireClose close = WireClose::keep,
                          std::optional<WireTime> deadline = std::nullopt) {
    WireResult result;
    result.close = close;
    result.deadline = deadline;
    for (const auto block : output) {
        result.output.push_back(owningBytes(block));
    }
    return result;
}

class WireBoundaryDouble final : public WireConnection {
public:
    WireBoundaryDouble(BoundaryJournal& journal, const WireLimits& limits, WireTime accepted)
        : journal_(journal), index_(journal.created(limits, accepted)), accepted_(accepted) {}

    ~WireBoundaryDouble() noexcept override {
        journal_.destroyed(index_);
    }

    WireResult handle(const WireInput& input) override {
        BoundaryEvent event;
        event.timestamp = input.now;
        event.budget = input.output_budget;
        if (const auto* incoming = std::get_if<WireBytes>(&input.event)) {
            event.kind = BoundaryEventKind::bytes;
            event.data = octets(incoming->bytes);
            journal_.observed(index_, event);
            return respond(event);
        }
        if (std::holds_alternative<WireTimer>(input.event)) {
            journal_.observed(index_, event);
            deadline_ = input.now == accepted_ ? std::optional{accepted_ + 100ms} : std::nullopt;
            return boundaryOutput({}, WireClose::keep, deadline_);
        }
        if (const auto* written = std::get_if<WireWritten>(&input.event)) {
            event.kind = BoundaryEventKind::written;
            event.written = written->bytes;
            journal_.observed(index_, event);
            return boundaryOutput({}, WireClose::keep, deadline_);
        }
        if (const auto* failure = std::get_if<WireFailure>(&input.event)) {
            event.kind = BoundaryEventKind::failure;
            event.failure = failure->kind;
        } else if (std::holds_alternative<WireEof>(input.event)) {
            event.kind = BoundaryEventKind::eof;
        } else {
            event.kind = BoundaryEventKind::stop;
        }
        journal_.observed(index_, event);
        // Exercise the transport rule for an invalid terminal reply.
        return boundaryOutput({"discard me"}, WireClose::keep, input.now + 1ms);
    }

private:
    WireResult respond(const BoundaryEvent& event) {
        if (event.data == "A") {
            deadline_ = event.timestamp + 40ms;
            return boundaryOutput({"ABCDE", "FG"}, WireClose::keep, deadline_);
        }
        if (event.data == "B") {
            deadline_.reset();
            return boundaryOutput({"HI"});
        }
        if (event.data == "T") {
            deadline_ = event.timestamp + 10ms;
            return boundaryOutput({"T"}, WireClose::keep, deadline_);
        }
        if (event.data == "o") {
            return boundaryOutput({std::string(event.budget + 1, '!')});
        }
        if (event.data == "d") {
            return boundaryOutput({"done"}, WireClose::after_flush, event.timestamp + 20ms);
        }
        if (event.data == "!") {
            throw std::runtime_error("scripted handle exception");
        }
        if (event.data == "p") {
            return boundaryOutput({"P"}, WireClose::keep, deadline_);
        }
        if (event.data == "q") {
            return boundaryOutput({"OK"}, WireClose::keep, deadline_);
        }
        return boundaryOutput({}, WireClose::keep, deadline_);
    }

    BoundaryJournal& journal_;
    std::size_t index_;
    WireTime accepted_;
    std::optional<WireTime> deadline_;
};

BrokerDependencies boundaryDependencies(BoundaryJournal& journal, ManualClock& clock,
                                       ScriptedWriter& writer) {
    return {
        [&](const WireLimits& limits, WireTime accepted) {
            return std::make_unique<WireBoundaryDouble>(journal, limits, accepted);
        },
        [&] { return clock.now(); },
        [&](StreamSocket& socket, std::span<const std::byte> data) {
            return writer.write(socket, data);
        },
    };
}

bool peerExchange(StreamSocket& peer, std::string_view message, std::string_view response) {
    if (!writePeer(peer, message)) {
        return false;
    }
    const auto received = readExactly(peer, response.size());
    return received.has_value() && *received == response;
}

bool destroyedOnce(const ConnectionLog& log) {
    return log.destroyed == 1;
}

std::optional<BoundaryEvent> eventFor(const ConnectionLog& log, std::string_view data) {
    const auto found = std::find_if(log.events.begin(), log.events.end(), [&](const BoundaryEvent& event) {
        return event.kind == BoundaryEventKind::bytes && event.data == data;
    });
    if (found == log.events.end()) {
        return std::nullopt;
    }
    return *found;
}

void checkEmptyDependencies() {
    for (int missing = 0; missing < 3; ++missing) {
        SCOPED_TRACE(missing);
        int calls = 0;
        BrokerDependencies dependencies{
            [&](const WireLimits&, WireTime) -> std::unique_ptr<WireConnection> {
                ++calls;
                return nullptr;
            },
            [&] {
                ++calls;
                return kAccept;
            },
            [&](StreamSocket&, std::span<const std::byte>) {
                ++calls;
                return WireWriteResult{WireWriteStatus::failed, 0};
            },
        };
        if (missing == 0) {
            dependencies.factory = {};
        } else if (missing == 1) {
            dependencies.clock = {};
        } else {
            dependencies.writer = {};
        }
        EXPECT_THROW({ BrokerServer server(quietLimits(), dependencies); }, Poco::InvalidArgumentException);
        EXPECT_EQ(calls, 0);
    }
}

void checkBoundaryTraffic() {
    WireLimits limits = quietLimits();
    limits.frame_bytes = 8;
    limits.output_bytes = 9;
    BoundaryJournal journal;
    ManualClock clock;
    ScriptedWriter writer;
    BrokerServer server(limits, boundaryDependencies(journal, clock, writer));
    const auto port = server.startLoopback();
    writer.allow(std::numeric_limits<std::size_t>::max());
    auto neighbor = connectPeer(port);
    ASSERT_TRUE(neighbor.has_value());
    ASSERT_TRUE(peerExchange(*neighbor, "p", "P"));
    EXPECT_THROW(server.startLoopback(), Poco::IllegalStateException);
    ASSERT_TRUE(peerExchange(*neighbor, "p", "P"));
    auto peer = connectPeer(port);
    ASSERT_TRUE(peer.has_value());
    ASSERT_TRUE(journal.waitCreated(2));

    writer.allow(2);
    ASSERT_TRUE(writePeer(*peer, "A"));
    EXPECT_EQ(readExactly(*peer, 2), std::optional<std::string>{"AB"});
    ASSERT_TRUE(writer.waitBlocked("CDEFG"));
    ASSERT_TRUE(journal.wait(1, [](const auto& log) {
        return hasEvent(log, BoundaryEventKind::written);
    }));
    ASSERT_TRUE(writePeer(*peer, "B"));
    ASSERT_TRUE(journal.wait(1, [](const auto& log) {
        return hasEvent(log, BoundaryEventKind::bytes, "B");
    }));
    const auto partialLog = journal.record(1);
    ASSERT_GE(partialLog.events.size(), 4u);
    EXPECT_EQ(partialLog.events[0].kind, BoundaryEventKind::timer);
    EXPECT_EQ(partialLog.events[0].timestamp, partialLog.accepted);
    EXPECT_EQ(partialLog.limits.frame_bytes, 8u);
    EXPECT_EQ(partialLog.limits.output_bytes, 9u);
    const auto a = eventFor(partialLog, "A");
    const auto b = eventFor(partialLog, "B");
    ASSERT_TRUE(a.has_value());
    ASSERT_TRUE(b.has_value());
    EXPECT_EQ(a->budget, 9u);
    EXPECT_EQ(b->budget, 4u);
    EXPECT_GE(b->timestamp, a->timestamp);
    EXPECT_EQ(eventCount(partialLog, BoundaryEventKind::written), 1u);
    const auto written = std::find_if(partialLog.events.begin(), partialLog.events.end(),
        [](const BoundaryEvent& event) { return event.kind == BoundaryEventKind::written; });
    ASSERT_NE(written, partialLog.events.end());
    EXPECT_EQ(written->written, 2u);
    EXPECT_EQ(written->budget, 4u);

    writer.allow(std::numeric_limits<std::size_t>::max());
    server.notifyClockChanged();
    EXPECT_EQ(readExactly(*peer, 7), std::optional<std::string>{"CDEFGHI"});
    ASSERT_TRUE(peerExchange(*peer, "T", "T"));
    clock.advance(10ms, server);
    ASSERT_TRUE(journal.wait(1, [](const auto& log) {
        return eventCount(log, BoundaryEventKind::timer) == 2;
    }));
    auto updated = journal.record(1);
    EXPECT_EQ(updated.events.back().timestamp, kAccept + 10ms);
    EXPECT_EQ(updated.events.back().kind, BoundaryEventKind::timer);
    clock.advance(1ms, server);
    ASSERT_TRUE(peerExchange(*peer, "p", "P"));
    EXPECT_EQ(eventCount(journal.record(1), BoundaryEventKind::timer), 2u);

    const std::string input(40, 'z');
    ASSERT_TRUE(writePeer(*peer, input));
    ASSERT_TRUE(journal.wait(1, [](const auto& log) {
        std::size_t received = 0;
        for (const auto& event : log.events) {
            if (event.data.starts_with('z')) {
                received += event.data.size();
            }
        }
        return received >= 40;
    }));
    std::string received;
    for (const auto& event : journal.record(1).events) {
        if (event.data.starts_with('z')) {
            EXPECT_LE(event.data.size(), 8u);
            received += event.data;
        }
    }
    EXPECT_EQ(received, input);

    ASSERT_TRUE(writePeer(*peer, "o"));
    expectClosed(*peer, {});
    ASSERT_TRUE(journal.wait(1, destroyedOnce));
    EXPECT_EQ(journal.record(1).events.back().data, "o");
    ASSERT_TRUE(peerExchange(*neighbor, "p", "P"));
    EXPECT_EQ(journal.record(0).destroyed, 0);
    server.stop();
    EXPECT_EQ(eventCount(journal.record(0), BoundaryEventKind::stop), 1u);
    EXPECT_EQ(journal.record(0).destroyed, 1);
    expectClosed(*neighbor, {});
    EXPECT_FALSE(connectPeer(port).has_value());
    EXPECT_THROW(server.startLoopback(), Poco::IllegalStateException);
    server.stop();
    EXPECT_EQ(eventCount(journal.record(0), BoundaryEventKind::stop), 1u);
}

enum class BoundaryFailure { eof, read, write, invalidZero, invalidLength, invalidBlocked,
                             invalidFailed, throwWriter, throwHandle, nullFactory, throwFactory };

void checkBoundaryFailure(BoundaryFailure failure) {
    BoundaryJournal journal;
    ManualClock clock;
    ScriptedWriter writer;
    auto dependencies = boundaryDependencies(journal, clock, writer);
    if (failure == BoundaryFailure::nullFactory || failure == BoundaryFailure::throwFactory) {
        dependencies.factory = [&](const WireLimits& limits, WireTime accepted) -> std::unique_ptr<WireConnection> {
            if (journal.count() == 1) {
                if (failure == BoundaryFailure::throwFactory) {
                    throw std::runtime_error("scripted factory exception");
                }
                return nullptr;
            }
            return std::make_unique<WireBoundaryDouble>(journal, limits, accepted);
        };
    }
    BrokerServer server(quietLimits(), dependencies);
    const auto port = server.startLoopback();
    writer.allow(std::numeric_limits<std::size_t>::max());
    auto neighbor = connectPeer(port);
    ASSERT_TRUE(neighbor.has_value());
    ASSERT_TRUE(peerExchange(*neighbor, "p", "P"));
    auto peer = connectPeer(port);
    ASSERT_TRUE(peer.has_value());
    if (failure == BoundaryFailure::nullFactory || failure == BoundaryFailure::throwFactory) {
        expectClosed(*peer, {});
        EXPECT_EQ(journal.count(), 1u);
        EXPECT_TRUE(peerExchange(*neighbor, "p", "P"));
        return;
    }
    ASSERT_TRUE(journal.waitCreated(2));
    switch (failure) {
        case BoundaryFailure::eof:
            ASSERT_TRUE(writePeer(*peer, "partial"));
            peer->shutdownSend();
            break;
        case BoundaryFailure::read:
            peer->setLinger(true, 0);
            peer->close();
            break;
        case BoundaryFailure::throwHandle:
            ASSERT_TRUE(writePeer(*peer, "!"));
            break;
        default:
            if (failure == BoundaryFailure::invalidZero) {
                writer.fail({WireWriteStatus::progress, 0});
            } else if (failure == BoundaryFailure::invalidLength) {
                writer.fail({WireWriteStatus::progress, 10});
            } else if (failure == BoundaryFailure::invalidBlocked) {
                writer.fail({WireWriteStatus::would_block, 1});
            } else if (failure == BoundaryFailure::invalidFailed) {
                writer.fail({WireWriteStatus::failed, 1});
            } else {
                writer.fail({WireWriteStatus::failed, 0}, failure == BoundaryFailure::throwWriter);
            }
            ASSERT_TRUE(writePeer(*peer, "p"));
            break;
    }
    if (failure != BoundaryFailure::read) {
        expectClosed(*peer, {});
    }
    ASSERT_TRUE(journal.wait(1, destroyedOnce));
    const auto log = journal.record(1);
    if (failure == BoundaryFailure::eof) {
        EXPECT_TRUE(hasEvent(log, BoundaryEventKind::bytes, "partial"));
        EXPECT_EQ(eventCount(log, BoundaryEventKind::eof), 1u);
        EXPECT_EQ(log.events.back().kind, BoundaryEventKind::eof);
    } else if (failure == BoundaryFailure::read || failure == BoundaryFailure::write) {
        EXPECT_EQ(eventCount(log, BoundaryEventKind::failure), 1u);
        EXPECT_EQ(log.events.back().failure, failure == BoundaryFailure::read
                     ? WireFailureKind::read : WireFailureKind::write);
    }
    EXPECT_EQ(eventCount(log, BoundaryEventKind::written), 0u);
    writer.clearFailure();
    EXPECT_TRUE(peerExchange(*neighbor, "p", "P"));
}

void checkBoundaryShutdown(bool useDestructor, bool expireDrain) {
    BoundaryJournal journal;
    ManualClock clock;
    ScriptedWriter writer;
    auto server = std::make_unique<BrokerServer>(quietLimits(), boundaryDependencies(journal, clock, writer));
    const auto port = server->startLoopback();
    writer.allow(std::numeric_limits<std::size_t>::max());
    auto active = connectPeer(port);
    ASSERT_TRUE(active.has_value());
    ASSERT_TRUE(peerExchange(*active, "p", "P"));
    auto draining = connectPeer(port);
    ASSERT_TRUE(draining.has_value());
    ASSERT_TRUE(journal.waitCreated(2));
    writer.allow(0);
    ASSERT_TRUE(writePeer(*draining, "d"));
    ASSERT_TRUE(writer.waitBlocked("done"));

    if (expireDrain) {
        clock.advance(20ms, *server);
        expectClosed(*draining, {});
        ASSERT_TRUE(journal.wait(1, destroyedOnce));
        writer.allow(std::numeric_limits<std::size_t>::max());
        server->notifyClockChanged();
        EXPECT_TRUE(peerExchange(*active, "p", "P"));
    }
    if (useDestructor) {
        server.reset();
    } else {
        server->stop();
        server->stop();
    }
    expectClosed(*active, {});
    expectClosed(*draining, {});
    EXPECT_FALSE(connectPeer(port).has_value());
    const auto activeLog = journal.record(0);
    EXPECT_EQ(eventCount(activeLog, BoundaryEventKind::stop), 1u);
    EXPECT_EQ(activeLog.destroyed, 1);
    const auto drainingLog = journal.record(1);
    EXPECT_EQ(eventCount(drainingLog, BoundaryEventKind::stop), 0u);
    EXPECT_EQ(drainingLog.destroyed, 1);
    EXPECT_EQ(drainingLog.events.back().data, "d");
}

void checkBoundaryStress() {
    BoundaryJournal journal;
    ManualClock clock;
    ScriptedWriter writer;
    BrokerServer server(quietLimits(), boundaryDependencies(journal, clock, writer));
    const auto port = server.startLoopback();
    writer.allow(std::numeric_limits<std::size_t>::max());
    auto neighbor = connectPeer(port);
    ASSERT_TRUE(neighbor.has_value());
    ASSERT_TRUE(peerExchange(*neighbor, "p", "P"));

    std::set<std::uint64_t> descriptors;
    bool reused = false;
    for (std::size_t index = 1; index <= 256; ++index) {
        SCOPED_TRACE(index);
        auto shortLived = connectPeer(port);
        ASSERT_TRUE(shortLived.has_value());
        ASSERT_TRUE(peerExchange(*shortLived, "p", "P"));
        if (const auto descriptor = writer.descriptor(); descriptor.has_value()) {
            reused = !descriptors.insert(*descriptor).second || reused;
        }
        shortLived->shutdownSend();
        expectClosed(*shortLived, {});
        ASSERT_TRUE(journal.wait(index, destroyedOnce));
        const auto log = journal.record(index);
        EXPECT_EQ(eventCount(log, BoundaryEventKind::bytes), 1u);
        EXPECT_EQ(eventCount(log, BoundaryEventKind::written), 1u);
        EXPECT_EQ(eventCount(log, BoundaryEventKind::eof), 1u);
        EXPECT_EQ(log.events.back().kind, BoundaryEventKind::eof);
    }
    EXPECT_EQ(journal.count(), 257u);
    ::testing::Test::RecordProperty("descriptor_reuse", reused ? "observed" : "not_observed");
    std::cout << "[ REQ-73-1 ] 256 accept/close exchanges, descriptor reuse "
              << (reused ? "observed" : "not observed") << '\n';

    ASSERT_TRUE(peerExchange(*neighbor, "p", "P"));
    writer.capChunk(1);
    for (std::size_t index = 0; index < 1000; ++index) {
        ASSERT_TRUE(peerExchange(*neighbor, "q", "OK")) << index;
    }
    const auto log = journal.record(0);
    EXPECT_EQ(log.destroyed, 0);
    EXPECT_EQ(eventCount(log, BoundaryEventKind::bytes), 1002u);
    for (const auto& event : log.events) {
        if (event.kind == BoundaryEventKind::bytes) {
            EXPECT_EQ(event.budget, quietLimits().output_bytes);
        }
    }
}

// REQ-73-1
TEST(WireContractTest, CapabilityNegotiation) {
    BrokerServer defaultServer;
    auto defaultPeer = connectPeer(defaultServer.startLoopback());
    ASSERT_TRUE(defaultPeer.has_value());
    ASSERT_TRUE(writePeer(*defaultPeer, kConnect));
    const auto defaultReply = readFrame(*defaultPeer);
    ASSERT_TRUE(defaultReply.starts_with("CONNECTED\n")) << defaultReply;
    expectConnected(defaultReply, "10000,10000");
    ASSERT_NO_FATAL_FAILURE(finishNeighbor(*defaultPeer));
    defaultServer.stop();

    ASSERT_NO_FATAL_FAILURE(checkConfiguredLimits());
    ASSERT_NO_FATAL_FAILURE(checkDecoder());
    ASSERT_NO_FATAL_FAILURE(checkReceiptBudgets());
    ASSERT_NO_FATAL_FAILURE(checkDirectHeartbeat());
    ASSERT_NO_FATAL_FAILURE(checkTcpDeadlines());
    ASSERT_NO_FATAL_FAILURE(checkExpiredErrorDrain());
    ASSERT_NO_FATAL_FAILURE(checkFrameLimits());

    BrokerServer server(quietLimits());
    const auto port = server.startLoopback();
    ASSERT_NO_FATAL_FAILURE(checkPositivePeers(port));
    ASSERT_NO_FATAL_FAILURE(checkHandshakeErrors(port));
}

// REQ-73-1
TEST(WireContractTest, WireReadyBlocks) {
    auto limits = quietLimits();
    limits.output_bytes = 9;
    BoundaryJournal journal;
    ManualClock clock;
    ScriptedWriter writer;
    BrokerServer server(limits, boundaryDependencies(journal, clock, writer));
    auto peer = connectPeer(server.startLoopback());
    ASSERT_TRUE(peer.has_value());
    ASSERT_TRUE(journal.waitCreated(1));

    // Both ready blocks must be offered immediately. The short write consumes
    // all of ABCDE and one byte of FG, leaving a nonzero offset in that block.
    writer.allow(6);
    ASSERT_TRUE(writePeer(*peer, "A"));
    EXPECT_EQ(readExactly(*peer, 6), std::optional<std::string>{"ABCDEF"});
    ASSERT_TRUE(writer.waitBlocked("G"));
    EXPECT_EQ(writer.firstOffer(), std::optional<std::string>{"ABCDEFG"});
    ASSERT_TRUE(journal.wait(0, [](const auto& log) {
        return eventCount(log, BoundaryEventKind::written) == 1;
    }));
    const auto partial = journal.record(0);
    const auto written = std::find_if(partial.events.begin(), partial.events.end(),
        [](const auto& event) { return event.kind == BoundaryEventKind::written; });
    ASSERT_NE(written, partial.events.end());
    EXPECT_EQ(written->written, 6u);
    EXPECT_EQ(written->budget, 8u);

    ASSERT_TRUE(writePeer(*peer, "B"));
    ASSERT_TRUE(journal.wait(0, [](const auto& log) {
        return hasEvent(log, BoundaryEventKind::bytes, "B");
    }));
    const auto queued = journal.record(0);
    const auto incoming = eventFor(queued, "B");
    ASSERT_TRUE(incoming.has_value());
    EXPECT_EQ(incoming->budget, 8u);
    EXPECT_EQ(eventCount(queued, BoundaryEventKind::written), 1u);
    ASSERT_TRUE(writer.waitBlocked("GHI"));

    writer.allow(std::numeric_limits<std::size_t>::max());
    server.notifyClockChanged();
    EXPECT_EQ(readExactly(*peer, 3), std::optional<std::string>{"GHI"});
    ASSERT_TRUE(journal.wait(0, [](const auto& log) {
        return eventCount(log, BoundaryEventKind::written) == 2;
    }));
    const auto resumed = journal.record(0);
    const auto lastWritten = std::find_if(resumed.events.rbegin(), resumed.events.rend(),
        [](const auto& event) { return event.kind == BoundaryEventKind::written; });
    ASSERT_NE(lastWritten, resumed.events.rend());
    EXPECT_EQ(lastWritten->written, 3u);
    EXPECT_EQ(lastWritten->budget, 9u);
    ASSERT_TRUE(peerExchange(*peer, "p", "P"));
}

// REQ-73-1
TEST(WireContractTest, WireConnectionBoundary) {
    ASSERT_NO_FATAL_FAILURE(checkBoundaryTraffic());
    ASSERT_NO_FATAL_FAILURE(checkEmptyDependencies());
    for (const auto failure : {BoundaryFailure::eof, BoundaryFailure::read, BoundaryFailure::write,
                               BoundaryFailure::invalidZero, BoundaryFailure::invalidLength,
                               BoundaryFailure::invalidBlocked, BoundaryFailure::invalidFailed,
                               BoundaryFailure::throwWriter, BoundaryFailure::throwHandle,
                               BoundaryFailure::nullFactory, BoundaryFailure::throwFactory}) {
        SCOPED_TRACE(static_cast<int>(failure));
        ASSERT_NO_FATAL_FAILURE(checkBoundaryFailure(failure));
    }
    ASSERT_NO_FATAL_FAILURE(checkBoundaryShutdown(false, true));
    ASSERT_NO_FATAL_FAILURE(checkBoundaryShutdown(false, false));
    ASSERT_NO_FATAL_FAILURE(checkBoundaryShutdown(true, false));
    ASSERT_NO_FATAL_FAILURE(checkBoundaryStress());
}

// REQ-73-2. The test peer uses the published bytes, without the broker's codec.
constexpr auto operationsCaps = "framing-v1,operations-v1"sv;
constexpr auto service = "/_tinymq/operations-v1/results"sv;
constexpr auto commands = "/_tinymq/operations-v1/commands"sv;
constexpr auto serviceId = "operations-v1-results"sv;
constexpr auto mediaType = "application/vnd.tinymq.operations-v1"sv;
constexpr auto normalRole = "client"sv;

void wireRequire(bool test, std::string_view detail) {
    if (!test) {
        throw std::runtime_error(std::string(detail));
    }
}

using WireFields = std::initializer_list<std::pair<unsigned char, std::string>>;

void appendBig(std::string& target, std::uint64_t value, unsigned count) {
    while (count > 0) {
        --count;
        target.push_back(static_cast<char>((value >> (8 * count)) & 255));
    }
}

std::string tagged(unsigned char tag, std::uint64_t value, unsigned count) {
    std::string result(1, static_cast<char>(tag));
    appendBig(result, value, count);
    return result;
}

std::string sizedTag(unsigned char tag, std::string_view bytes) {
    auto out = tagged(tag, bytes.size(), 4);
    out.append(bytes);
    return out;
}

std::string stringTag(std::string_view bytes) { return sizedTag(8, bytes); }
std::string intTag(std::int32_t n) { return tagged(4, static_cast<std::uint32_t>(n), 4); }
std::string longTag(std::int64_t n) { return tagged(5, static_cast<std::uint64_t>(n), 8); }
std::string listTag(std::span<const std::string> items) {
    auto out = tagged(11, items.size(), 2);
    for (const auto& item : items) {
        out += item;
    }
    return out;
}

std::string listTag(std::initializer_list<std::string> items) {
    return listTag(std::span(items.begin(), items.size()));
}

std::string tmq(WireFields entries = {}) {
    std::string result = "TMQ1";
    appendBig(result, entries.size(), 2);
    for (const auto& [key, value] : entries) {
        result.push_back(static_cast<char>(key));
        result += value;
    }
    return result;
}

std::string wireMap(std::initializer_list<std::pair<std::string_view, std::string>> entries = {}) {
    std::string result;
    appendBig(result, entries.size(), 2);
    for (const auto& [name, value] : entries) {
        appendBig(result, name.size(), 4);
        result.append(name);
        result += value;
    }
    return result;
}

std::string envelope(unsigned char kind, std::string_view value = {}, WireFields fields = {},
                     std::string properties = wireMap()) {
    auto result = tmq(fields);
    result += properties;
    result.push_back(static_cast<char>(kind));
    result.append(value);
    return sizedTag(13, result);
}

std::string wireText(std::string_view value) { return envelope(1, stringTag(value)); }

class WireValueReader {
public:
    explicit WireValueReader(std::string_view data) : data_(data) {}

    std::string_view take(std::size_t size) {
        wireRequire(size <= data_.size(), "truncated TMQ1");
        const auto value = data_.substr(0, size);
        data_.remove_prefix(size);
        return value;
    }

    std::uint64_t number(unsigned count) {
        std::uint64_t value = 0;
        for (const unsigned char byte : take(count)) {
            value = (value << 8) | byte;
        }
        return value;
    }

    std::string_view value() {
        const auto first = data_;
        const auto tag = number(1);
        if (tag == 8 || tag == 9 || tag == 13) {
            take(static_cast<std::size_t>(number(4)));
        } else if (tag == 11) {
            const auto count = number(2);
            for (std::uint64_t i = 0; i < count; ++i) {
                value();
            }
        } else if (tag == 12) {
            map();
        } else {
            constexpr std::array<unsigned, 11> sizes{0, 1, 1, 2, 4, 8, 4, 8, 0, 0, 2};
            wireRequire(tag < sizes.size(), "unknown TMQ1 tag");
            take(sizes.at(static_cast<std::size_t>(tag)));
        }
        return first.substr(0, first.size() - data_.size());
    }

    void map() {
        const auto count = number(2);
        for (std::uint64_t i = 0; i < count; ++i) {
            take(static_cast<std::size_t>(number(4)));
            value();
        }
    }

    std::map<unsigned, std::string_view> entries() {
        wireRequire(take(4) == "TMQ1", "bad message magic");
        const auto count = number(2);
        std::map<unsigned, std::string_view> fields;
        for (std::uint64_t i = 0; i < count; ++i) {
            const auto key = static_cast<unsigned>(number(1));
            wireRequire(!fields.contains(key), "duplicate returned TMQ1 key");
            fields.emplace(key, value());
        }
        return fields;
    }

    std::string_view remaining() const { return data_; }

private:
    std::string_view data_;
};

std::string wireString(std::string_view field) {
    WireValueReader decoder(field);
    wireRequire(decoder.number(1) == 8, "expected string tag");
    const auto content = decoder.take(static_cast<std::size_t>(decoder.number(4)));
    wireRequire(decoder.remaining().empty(), "trailing string data");
    return std::string(content);
}

std::string wireValue(std::string_view record, unsigned key) {
    WireValueReader decoder(record);
    auto fields = decoder.entries();
    wireRequire(decoder.remaining().empty(), "trailing TMQ1");
    return std::string(fields.at(key));
}

struct MessageBody {
    explicit MessageBody(std::string_view field) {
        WireValueReader decoder(field);
        wireRequire(decoder.number(1) == 13, "expected envelope tag");
        const auto bytes = decoder.take(static_cast<std::size_t>(decoder.number(4)));
        wireRequire(decoder.remaining().empty(), "trailing envelope data");
        WireValueReader envelopeReader(bytes);
        headers = envelopeReader.entries();
        envelopeReader.map();
        kind = static_cast<unsigned>(envelopeReader.number(1));
        payload = envelopeReader.remaining();
    }

    std::map<unsigned, std::string_view> headers;
    unsigned kind = 0;
    std::string_view payload;
};

std::string receivedText(std::string_view message) {
    const auto env = wireValue(message, 2);
    MessageBody decoded(env);
    wireRequire(decoded.kind == 1, "expected TextMessage");
    return wireString(decoded.payload);
}

struct PeerFrame {
    std::string command;
    std::map<std::string, std::string, std::less<>> headers;
    std::string body;
    std::string raw;

    std::string get(std::string_view name) const {
        const auto found = headers.find(name);
        return found == headers.end() ? "" : found->second;
    }

    std::string diagnostic() const {
        return command + (get("message").empty() ? "" : " " + get("message"));
    }
};

std::string unescapePeerHeader(std::string_view value) {
    std::string result;
    while (!value.empty()) {
        const char next = value.front();
        value.remove_prefix(1);
        if (next != '\\') {
            result.push_back(next);
            continue;
        }
        wireRequire(!value.empty(), "incomplete STOMP escape");
        const char escaped = value.front();
        value.remove_prefix(1);
        switch (escaped) {
        case 'c': result.push_back(':'); break;
        case 'n': result.push_back('\n'); break;
        case 'r': result.push_back('\r'); break;
        case '\\': result.push_back('\\'); break;
        default: wireRequire(false, "unexpected STOMP escape");
        }
    }
    return result;
}

struct RequiredOperationsUnsupported : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class OperationsPeer {
public:
    explicit OperationsPeer(std::uint16_t port) {
        auto peer = connectPeer(port);
        wireRequire(peer.has_value(), "cannot connect loopback peer");
        socket = std::move(*peer);
    }

    void write(std::string_view data) {
        wireRequire(writePeer(socket, data), "failed to send STOMP frame");
    }

    PeerFrame read() {
        PeerFrame result;
        const auto deadline = std::chrono::steady_clock::now() + kWait;
        do {
            result.command = readLine(deadline);
        } while (result.command.empty());
        result.raw = result.command + '\n';
        for (;;) {
            const auto line = readLine(deadline);
            result.raw += line + '\n';
            if (line.empty()) {
                break;
            }
            const auto split = line.find(':');
            wireRequire(split != std::string::npos, "invalid STOMP header");
            result.headers.emplace(unescapePeerHeader(std::string_view(line).substr(0, split)),
                                   unescapePeerHeader(std::string_view(line).substr(split + 1)));
        }
        if (result.headers.contains("content-length")) {
            const auto length = result.get("content-length");
            std::size_t size = 0;
            const auto parsed = std::from_chars(length.data(), length.data() + length.size(), size);
            wireRequire(parsed.ec == std::errc{} && parsed.ptr == length.data() + length.size() &&
                size <= 65536, "invalid returned content-length");
            result.body = extract(size, deadline);
            wireRequire(extract(1, deadline).front() == '\0', "missing STOMP frame terminator");
        } else {
            result.body = through('\0', deadline);
        }
        result.raw += result.body;
        result.raw.push_back('\0');
        return result;
    }

    std::string take(std::size_t count) {
        return extract(count, std::chrono::steady_clock::now() + kWait);
    }

    void prepend(std::string_view prefix) { buffer_.insert(0, prefix); }

    void expectEof() {
        wireRequire(buffer_.empty(), "unexpected frame data before EOF");
        char value{};
        wireRequire(readPeer(socket, &value, 1, std::chrono::steady_clock::now() + kWait) == 0,
                    "expected immediate protocol close");
    }

    PeerFrame connect(std::string_view required = "operations-v1",
                      std::string_view offered = operationsCaps,
                      std::string_view heartbeat = {}) {
        std::string headers;
        if (!offered.empty()) {
            headers = "x-tinymq-capabilities:" + std::string(offered) + "\n";
        }
        if (!required.empty()) {
            headers += "x-tinymq-required-capabilities:" + std::string(required) + "\n";
        }
        if (!heartbeat.empty()) {
            headers += "heart-beat:" + std::string(heartbeat) + "\n";
        }
        write(handshake(headers));
        return read();
    }

    void negotiate(std::string_view heartbeat = {}) {
        const auto result = connect("operations-v1", operationsCaps, heartbeat);
        if (result.diagnostic() == "ERROR capability") {
            throw RequiredOperationsUnsupported("operations-v1 required: expected CONNECTED framing-v1,operations-v1, observed ERROR capability");
        }
        wireRequire(result.command == "CONNECTED" && result.get("x-tinymq-capabilities") == operationsCaps,
            "operations-v1 required: expected CONNECTED framing-v1,operations-v1, observed " + result.diagnostic());
    }

    static std::string serviceSubscription(std::string_view id = serviceId,
                                           std::string_view ack = "auto", std::string_view rid = "subscribe") {
        std::string headers = "destination:" + std::string(service) + "\n";
        if (!id.empty()) {
            headers += "id:" + std::string(id) + "\n";
        }
        if (!ack.empty()) {
            headers += "ack:" + std::string(ack) + "\n";
        }
        if (!rid.empty()) {
            headers += "receipt:" + std::string(rid) + "\n";
        }
        return frame("SUBSCRIBE", headers);
    }

    void subscribe() {
        write(serviceSubscription());
        verifyReceipt(read(), "subscribe");
    }

    void start(std::string_view heartbeat = {}) {
        negotiate(heartbeat);
        subscribe();
    }

    static void verifyReceipt(const PeerFrame& response, std::string_view id) {
        wireRequire(response.command == "RECEIPT" && response.get("receipt-id") == id &&
            response.body.empty(), "expected RECEIPT for " + std::string(id) + ", observed " + response.diagnostic());
    }

    std::string makeId() { return "r" + std::to_string(++request_); }

    static std::string requestFrame(std::string_view operation, std::string_view sid,
                                    std::string_view payload, std::string_view id,
                                    std::string_view extra = {}, bool withType = true, bool withLength = true) {
        std::string headers = "destination:" + std::string(commands) + "\nreceipt:" + std::string(id) + "\n";
        if (!operation.empty()) {
            headers += "x-tinymq-operation:" + std::string(operation) + "\n";
        }
        if (!sid.empty()) {
            headers += "x-tinymq-session:" + std::string(sid) + "\n";
        }
        if (withType) {
            headers += "content-type:" + std::string(mediaType) + "\n";
        }
        if (withLength) {
            headers += "content-length:" + std::to_string(payload.size()) + "\n";
        }
        headers.append(extra);
        return frame("SEND", headers, payload);
    }

    std::string send(std::string_view operation, std::string_view sid, WireFields args = {}) {
        const auto id = makeId();
        write(requestFrame(operation, sid, tmq(args), id));
        return id;
    }

    void verifyMessage(const PeerFrame& result, std::string_view id) {
        wireRequire(result.command == "MESSAGE" && result.get("x-tinymq-command-id") == id &&
            result.get("destination") == service && result.get("subscription") == serviceId &&
            result.get("content-type") == mediaType && result.get("content-length") == std::to_string(result.body.size()) &&
            !result.headers.contains("ack"), "invalid MESSAGE envelope for " + std::string(id));
        const auto mid = result.get("message-id");
        wireRequire(!mid.empty() && messageIds_.insert(mid).second, "stale or missing MESSAGE id");
    }

    PeerFrame terminal(std::string_view id, std::string_view expected = "ok") {
        auto result = read();
        verifyMessage(result, id);
        wireRequire(result.get("x-tinymq-result") == expected, "expected " + std::string(expected) +
            " for " + std::string(id) + ", observed " + result.get("x-tinymq-result"));
        if (expected != "ok") {
            wireRequire(result.body == tmq(), "failed operation has a nonempty result");
        }
        return result;
    }

    PeerFrame finish(std::string_view id, std::string_view expected = "ok") {
        verifyReceipt(read(), id);
        return terminal(id, expected);
    }

    PeerFrame call(std::string_view operation, std::string_view sid = {}, WireFields args = {},
                   std::string_view expected = "ok") {
        const auto id = send(operation, sid, args);
        auto result = finish(id, expected);
        if (expected == "ok" && !sid.empty()) {
            wireRequire(result.get("x-tinymq-session") == sid, "result addressed the wrong session");
        }
        return result;
    }

    std::string session(std::string_view mode = normalRole) {
        const auto result = call("SESSION_OPEN", {}, {{1, stringTag(mode)}});
        const auto sid = result.get("x-tinymq-session");
        wireRequire(!sid.empty(), "missing new session handle");
        return sid;
    }

    PeerFrame destination(std::string_view sid, std::string_view kind, std::string_view name = {}) {
        return name.empty() ? call("DESTINATION_OPEN", sid, {{1, stringTag(kind)}})
            : call("DESTINATION_OPEN", sid, {{1, stringTag(kind)}, {2, stringTag(name)}});
    }

    std::string queue(std::string_view sid, std::string_view name) {
        return wireString(wireValue(destination(sid, "queue", name).body, 1));
    }

    std::string consumer(std::string_view sid, std::string_view dst, std::string_view type = "queue") {
        return wireString(wireValue(call("SUBSCRIBE", sid, {{1, stringTag(dst)}, {2, stringTag(type)}}).body, 1));
    }

    void sendText(std::string_view sid, std::string_view dst, std::string_view value, int mode = 2) {
        call("SEND", sid, {{1, stringTag(dst)}, {2, wireText(value)}, {3, intTag(mode)}});
    }

    void verifyDelivery(const PeerFrame& result, std::string_view id,
                        std::string_view sid, std::string_view consumer) {
        verifyMessage(result, id);
        wireRequire(!result.headers.contains("x-tinymq-result") && result.get("x-tinymq-session") == sid &&
            result.get("x-tinymq-consumer") == consumer && !result.get("x-tinymq-ack").empty(),
            "missing or mismatched delivery metadata");
    }

    PeerFrame delivery(std::string_view id, std::string_view sid, std::string_view consumer) {
        auto result = read();
        verifyDelivery(result, id, sid, consumer);
        return result;
    }

    PeerFrame receive(std::string_view sid, std::string_view consumer) {
        const auto id = send("RECEIVE", sid, {{1, stringTag(consumer)}});
        verifyReceipt(read(), id);
        auto result = delivery(id, sid, consumer);
        wireRequire(terminal(id).body == tmq({{1, intTag(1)}}), "RECEIVE count was not one");
        return result;
    }

    void empty(std::string_view sid, std::string_view consumer) {
        wireRequire(call("RECEIVE", sid, {{1, stringTag(consumer)}}).body == tmq({{1, intTag(0)}}),
                    "RECEIVE did not return zero");
    }

    StreamSocket socket;

private:
    void fill(WireTime deadline) {
        std::array<char, 8192> chunk{};
        const auto count = readPeer(socket, chunk.data(), static_cast<int>(chunk.size()), deadline);
        wireRequire(count > 0, count == 0 ? "unexpected peer EOF" : "peer read deadline exceeded");
        buffer_.append(chunk.data(), static_cast<std::size_t>(count));
    }

    std::string extract(std::size_t count, WireTime deadline) {
        while (buffer_.size() < count) {
            fill(deadline);
        }
        std::string result = buffer_.substr(0, count);
        buffer_.erase(0, count);
        return result;
    }

    std::string through(char value, WireTime deadline) {
        for (;;) {
            const auto found = buffer_.find(value);
            if (found != std::string::npos) {
                auto result = buffer_.substr(0, found);
                buffer_.erase(0, found + 1);
                return result;
            }
            wireRequire(buffer_.size() < 65536, "missing delimiter in STOMP frame");
            fill(deadline);
        }
    }

    std::string readLine(WireTime deadline) {
        auto line = through('\n', deadline);
        if (line.ends_with('\r')) {
            line.pop_back();
        }
        return line;
    }

    std::string buffer_;
    std::set<std::string> messageIds_;
    unsigned request_ = 0;
};

struct OperationsStorage {
    std::string path = Poco::TemporaryFile::tempName();
    ~OperationsStorage() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

WireLimits operationLimits() {
    auto limits = quietLimits();
    limits.frame_bytes = 131072;
    limits.header_bytes = 1024;
    limits.header_count = 16;
    limits.output_bytes = 262144;
    return limits;
}

class OperationsFixture {
public:
    using DependenciesConfig = std::function<void(BrokerDependencies&)>;

    explicit OperationsFixture(WireLimits limits = operationLimits(), DependenciesConfig config = {})
        : storage(), exchange(std::make_shared<Exchange>(Poco::Path(storage.path))),
          server(limits, dependencies(exchange, config)), port(server.startLoopback()) {}

    static BrokerDependencies dependencies(const std::shared_ptr<Exchange>& exchange, const DependenciesConfig& config = {}) {
        auto deps = BrokerServer::productionDependencies();
        deps.exchange = exchange;
        if (config) {
            config(deps);
        }
        return deps;
    }

    OperationsStorage storage;
    std::shared_ptr<Exchange> exchange;
    BrokerServer server;
    std::uint16_t port;
};

using Point = internal::WireOperationTestPoint;

class OperationEvents {
public:
    void hold(std::string_view id) {
        const std::lock_guard lock(mutex_);
        blocked_.emplace(id);
    }

    void observe(internal::WireOperationTestEvent event) {
        std::unique_lock lock(mutex_);
        events_.emplace(event.point, event.receipt_id);
        changed_.notify_all();
        if (event.point == Point::before_core) {
            changed_.wait(lock, [&] { return !blocked_.contains(event.receipt_id); });
        }
    }

    bool wait(Point point, std::string_view id) {
        std::unique_lock lock(mutex_);
        const auto marker = std::pair{point, std::string(id)};
        return changed_.wait_for(lock, kWait, [&] { return events_.contains(marker); });
    }

    void release(std::string_view id) {
        const std::lock_guard lock(mutex_);
        blocked_.erase(std::string(id));
        changed_.notify_all();
    }

    void releaseAll() {
        const std::lock_guard lock(mutex_);
        blocked_.clear();
        changed_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::set<std::string, std::less<>> blocked_;
    std::set<std::pair<Point, std::string>> events_;
};

struct ReleaseOperations {
    OperationEvents& events;
    ~ReleaseOperations() { events.releaseAll(); }
};

// REQ-73-2
TEST(WireContractTest, OperationsCapability) {
    try {
        OperationsFixture fixture;
        {
            OperationsPeer supported(fixture.port);
            supported.start();
            supported.call("CONNECTION_START");
            const auto sid = supported.session();
            const auto q = supported.queue(sid, "capability");
            const auto sub = supported.consumer(sid, q);
            supported.sendText(sid, q, "capability round trip");
            EXPECT_EQ(receivedText(supported.receive(sid, sub).body), "capability round trip");
        }
        {
            OperationsPeer plain(fixture.port);
            const auto response = plain.connect({}, {});
            EXPECT_EQ(response.command, "CONNECTED");
            EXPECT_FALSE(response.headers.contains("x-tinymq-capabilities"));
            plain.write(OperationsPeer::serviceSubscription());
            const auto failure = plain.read();
            EXPECT_EQ(failure.diagnostic(), "ERROR unsupported-command");
            plain.expectEof();
        }
        {
            OperationsPeer plain(fixture.port);
            EXPECT_EQ(plain.connect({}, {}).command, "CONNECTED");
            plain.send("CONNECTION_START", {});
            EXPECT_EQ(plain.read().diagnostic(), "ERROR unsupported-command");
            plain.expectEof();
        }
        {
            OperationsPeer framingOnly(fixture.port);
            const auto response = framingOnly.connect("framing-v1", "framing-v1");
            ASSERT_EQ(response.command, "CONNECTED");
            EXPECT_EQ(response.get("x-tinymq-capabilities"), "framing-v1");
            framingOnly.write(OperationsPeer::serviceSubscription());
            EXPECT_EQ(framingOnly.read().diagnostic(), "ERROR unsupported-command");
            framingOnly.expectEof();
        }
        auto invalidSubscription = [&](std::string_view input) {
            OperationsPeer peer(fixture.port);
            peer.negotiate();
            peer.write(input);
            EXPECT_EQ(peer.read().diagnostic(), "ERROR syntax");
            peer.expectEof();
        };
        invalidSubscription(OperationsPeer::serviceSubscription("7"));
        invalidSubscription(OperationsPeer::serviceSubscription(""));
        invalidSubscription(OperationsPeer::serviceSubscription(serviceId, ""));
        invalidSubscription(OperationsPeer::serviceSubscription(serviceId, "client"));
        invalidSubscription(OperationsPeer::serviceSubscription(serviceId, "auto", ""));
        invalidSubscription(OperationsPeer::serviceSubscription(serviceId, "auto", "bad id"));
        invalidSubscription(frame("SUBSCRIBE", "id:operations-v1-results\nack:auto\nreceipt:r\n"
            "destination:/_tinymq/operations-v1/results\ncontent-length:1\n", "x"));
        {
            OperationsPeer early(fixture.port);
            early.negotiate();
            early.send("CONNECTION_START", {});
            EXPECT_EQ(early.read().diagnostic(), "ERROR syntax");
            early.expectEof();
        }
        {
            OperationsPeer early(fixture.port);
            early.negotiate();
            early.write(frame("SEND", "destination:/other\nreceipt:r\n"));
            EXPECT_EQ(early.read().diagnostic(), "ERROR unsupported-command");
            early.expectEof();
        }
        for (const auto [optional, required, expected] : std::array{
                 std::array{"operations-v1", "", "CONNECTED"},
                 std::array{"operations-v1", "operations-v1", "ERROR capability"},
                 std::array{"framing-v1,unknown-v1", "unknown-v1", "ERROR capability"},
                 std::array{"framing-v1", "operations-v1", "ERROR capability"}}) {
            SCOPED_TRACE(optional);
            OperationsPeer peer(fixture.port);
            const auto result = peer.connect(required, optional);
            EXPECT_EQ(result.diagnostic(), expected);
            EXPECT_FALSE(result.headers.contains("x-tinymq-capabilities"));
            if (result.command == "ERROR") {
                peer.expectEof();
            }
        }
        auto limited = operationLimits();
        limited.header_bytes = 1023;
        OperationsFixture insufficient(limited);
        OperationsPeer rejected(insufficient.port);
        EXPECT_EQ(rejected.connect().diagnostic(), "ERROR capability");
        rejected.expectEof();
    } catch (const RequiredOperationsUnsupported& error) {
        ADD_FAILURE() << error.what();
    }
}

// REQ-73-2
TEST(WireContractTest, SessionAndReceiptIsolation) {
    try {
        OperationEvents events;
        OperationsFixture fixture(operationLimits(), [&](BrokerDependencies& deps) {
            deps.observe_operations = [&](auto event) { events.observe(event); };
        });
        ReleaseOperations release{events};
        OperationsPeer peer(fixture.port);
        peer.start();
        peer.call("CONNECTION_START");
        const auto client = peer.session();
        const auto tx = peer.session("transacted");
        ASSERT_NE(client, tx);
        const auto in = peer.queue(client, "isolation-in");
        const auto inTx = peer.queue(tx, "isolation-in");
        const auto out = peer.queue(tx, "isolation-out");
        const auto clientSub = peer.consumer(client, in);
        const auto txSub = peer.consumer(tx, inTx);
        const auto outClient = peer.queue(client, "isolation-out");
        const auto output = peer.consumer(client, outClient);
        peer.sendText(client, in, "client");
        EXPECT_EQ(receivedText(peer.receive(client, clientSub).body), "client");
        peer.call("ACK_SESSION", client);
        peer.call("RECEIVE", tx, {{1, stringTag(clientSub)}}, "invalid-handle");
        peer.sendText(client, in, "transaction input");
        EXPECT_EQ(receivedText(peer.receive(tx, txSub).body), "transaction input");
        peer.sendText(tx, out, "transaction output");
        peer.empty(client, output);

        OperationsPeer neighbor(fixture.port);
        neighbor.start();
        constexpr auto commitId = "commit-held"sv;
        events.hold(commitId);
        peer.write(OperationsPeer::requestFrame("COMMIT", tx, tmq(), commitId));
        OperationsPeer::verifyReceipt(peer.read(), commitId);
        ASSERT_TRUE(events.wait(Point::before_core, commitId));
        neighbor.call("CONNECTION_START");
        events.release(commitId);
        const auto committed = peer.terminal(commitId);
        EXPECT_EQ(committed.get("x-tinymq-session"), tx);
        EXPECT_EQ(committed.body, tmq());
        EXPECT_EQ(receivedText(peer.receive(client, output).body), "transaction output");
        peer.call("ACK_SESSION", client);
        peer.empty(tx, txSub);
        peer.call("SESSION_CLOSE", tx);
        peer.call("RECEIVE", tx, {{1, stringTag(txSub)}}, "invalid-handle");
        peer.empty(client, output);
    } catch (const RequiredOperationsUnsupported& error) {
        ADD_FAILURE() << error.what();
    }
}

std::string hexBytes(std::string_view text) {
    std::string out;
    while (!text.empty()) {
        wireRequire(text.size() >= 2, "invalid hex fixture");
        unsigned value = 0;
        const auto parsed = std::from_chars(text.data(), text.data() + 2, value, 16);
        wireRequire(parsed.ec == std::errc{} && parsed.ptr == text.data() + 2, "invalid hex fixture");
        out.push_back(static_cast<char>(value));
        text.remove_prefix(2);
        if (!text.empty()) {
            wireRequire(text.front() == ' ', "invalid hex fixture delimiter");
            text.remove_prefix(1);
        }
    }
    return out;
}

// REQ-73-2
TEST(WireContractTest, OperationsEncoding) {
    try {
        OperationsFixture fixture;
        OperationsPeer peer(fixture.port);
        peer.start();
        peer.call("CONNECTION_START");
        const auto sid = peer.session();
        const auto q = peer.queue(sid, "encoding");
        const auto sub = peer.consumer(sid, q);
        EXPECT_EQ(tmq(), hexBytes("54 4d 51 31 00 00"));
        EXPECT_EQ(tmq({{1, stringTag("client")}}),
                  hexBytes("54 4d 51 31 00 01 01 08 00 00 00 06 63 6c 69 65 6e 74"));
        EXPECT_EQ(tmq({{1, stringTag("1")}, {2, envelope(0)}}),
                  hexBytes("54 4d 51 31 00 02 01 08 00 00 00 01 31 02 0d 00 00 00 09 54 4d 51 31 00 00 00 00 00"));

        struct BodyCase { unsigned char kind; std::string payload; std::string_view expected; };
        const auto objectName = stringTag("C");
        const auto objectBytes = sizedTag(9, "\xff"sv);
        const auto emptyObject = sizedTag(9, {});
        const std::array cases{
            BodyCase{0, {}, "54 4d 51 31 00 00 00 00 00"},
            BodyCase{1, stringTag("A"), "54 4d 51 31 00 00 00 00 01 08 00 00 00 01 41"},
            BodyCase{1, stringTag("A\0B"sv), "54 4d 51 31 00 00 00 00 01 08 00 00 00 03 41 00 42"},
            BodyCase{1, stringTag("\xef\xbb\xbfx"sv), "54 4d 51 31 00 00 00 00 01 08 00 00 00 04 ef bb bf 78"},
            BodyCase{2, sizedTag(9, "\0\xff"sv), "54 4d 51 31 00 00 00 00 02 09 00 00 00 02 00 ff"},
            BodyCase{3, std::string(1, '\x0c') + wireMap({{"p", intTag(7)}}),
                "54 4d 51 31 00 00 00 00 03 0c 00 01 00 00 00 01 70 04 00 00 00 07"},
            BodyCase{4, listTag({tagged(1, 1, 1), tagged(10, 'A', 2)}),
                "54 4d 51 31 00 00 00 00 04 0b 00 02 01 01 0a 00 41"},
            BodyCase{5, std::string(1, '\0'), "54 4d 51 31 00 00 00 00 05 00"},
            BodyCase{5, emptyObject, "54 4d 51 31 00 00 00 00 05 09 00 00 00 00"},
            BodyCase{5, objectName + objectBytes,
                "54 4d 51 31 00 00 00 00 05 08 00 00 00 01 43 09 00 00 00 01 ff"},
        };
        for (const auto& row : cases) {
            SCOPED_TRACE(row.expected);
            const auto input = envelope(row.kind, row.payload);
            EXPECT_EQ(std::string_view(input).substr(5), hexBytes(row.expected));
            peer.call("SEND", sid, {{1, stringTag(q)}, {2, input}});
            const auto delivery = peer.receive(sid, sub);
            const auto output = wireValue(delivery.body, 2);
            const MessageBody value(output);
            EXPECT_EQ(value.kind, row.kind);
            EXPECT_EQ(value.payload, row.payload);
            EXPECT_EQ(value.headers.size(), 12u);
            EXPECT_EQ(value.headers.at(5), intTag(2));
            peer.call("ACK_SESSION", sid);
        }
        const auto properties = wireMap({
            {"bool", tagged(1, 1, 1)}, {"byte", tagged(2, 255, 1)},
            {"double", tagged(7, 0x3ff0000000000000ULL, 8)}, {"float", tagged(6, 0x3f800000, 4)},
            {"int", intTag(7)}, {"long", longTag(42)}, {"null", tagged(0, 0, 0)},
            {"short", tagged(3, 42, 2)}, {"str", stringTag("x")}
        });
        for (const auto& correlation : {sizedTag(9, "\0\xff"sv), sizedTag(9, {}), stringTag({})}) {
            const auto input = envelope(1, stringTag("typed"), {{1, correlation}}, properties);
            peer.call("SEND", sid, {{1, stringTag(q)}, {2, input}});
            const auto env = wireValue(peer.receive(sid, sub).body, 2);
            WireValueReader result(std::string_view(env).substr(5));
            EXPECT_EQ(result.entries().at(1), correlation);
            EXPECT_EQ(result.take(properties.size()), properties);
            peer.call("ACK_SESSION", sid);
        }

        const auto invalidGroup = [&](std::string_view body) {
            const auto id = peer.makeId();
            peer.write(OperationsPeer::requestFrame("SEND", sid, body, id));
            peer.finish(id, "invalid-argument");
        };
        invalidGroup(tmq({{1, stringTag(q)}, {1, stringTag(q)}, {2, envelope(0)}}));
        invalidGroup(tmq({{1, stringTag(q)}, {2, envelope(1)}}));
        invalidGroup(tmq({{1, stringTag(q)}, {2, envelope(2, intTag(0))}}));
        invalidGroup(tmq({{1, stringTag(q)}, {2, envelope(0)}}) + std::string(1, '\0'));
        invalidGroup(tmq({{1, "\x7f"}, {2, envelope(0)}}));
        for (const auto handle : {"0", "007", "18446744073709551616"}) {
            EXPECT_FALSE(peer.call("RECEIVE", handle, {{1, stringTag(sub)}}, "invalid-argument")
                .headers.contains("x-tinymq-session"));
            peer.call("RECEIVE", sid, {{1, stringTag(handle)}}, "invalid-argument");
        }
        constexpr auto unknownSession = "18446744073709551615"sv;
        EXPECT_EQ(peer.call("RECEIVE", unknownSession, {{1, stringTag(sub)}}, "invalid-handle")
            .get("x-tinymq-session"), unknownSession);
        for (const auto& [type, length] : {std::pair{false, true}, std::pair{true, false}}) {
            const auto id = peer.makeId();
            peer.write(OperationsPeer::requestFrame("SEND", sid, length ? tmq() : "", id, {}, type, length));
            peer.finish(id, "invalid-argument");
        }
        const auto emptyRecord = tmq();
        const auto openRecord = tmq({{1, stringTag("client")}});
        const auto receiveRecord = tmq({{1, stringTag(sub)}});
        const auto invalidHeaders = [&](std::string_view operation, std::string_view suppliedSession,
                                        std::string_view body, std::string_view expectedSession,
                                        std::string_view extra = {}, bool withType = true) {
            SCOPED_TRACE(std::string(operation) + " " + std::string(extra));
            const auto id = peer.makeId();
            peer.write(OperationsPeer::requestFrame(operation, suppliedSession, body, id, extra, withType));
            const auto reply = peer.finish(id, "invalid-argument");
            if (expectedSession.empty()) {
                EXPECT_FALSE(reply.headers.contains("x-tinymq-session"));
            } else {
                EXPECT_EQ(reply.get("x-tinymq-session"), expectedSession);
            }
        };
        invalidHeaders("", sid, receiveRecord, {});
        invalidHeaders("NO_SUCH_COMMAND", sid, receiveRecord, {});
        invalidHeaders("RECEIVE", sid, receiveRecord, sid, "content-type:text/plain\n", false);
        invalidHeaders("RECEIVE", sid, receiveRecord, sid, "unexpected:field\n");
        invalidHeaders("RECEIVE", {}, receiveRecord, {});
        invalidHeaders("CONNECTION_STOP", sid, emptyRecord, {});
        invalidHeaders("SESSION_OPEN", sid, openRecord, {});
        peer.call("SEND", sid, {{1, stringTag(q)}, {2, wireText("ok")}, {3, intTag(1)},
                              {4, intTag(0)}, {5, longTag(1)}, {6, longTag(0)}});
        peer.call("SEND", sid, {{1, stringTag(q)}, {2, wireText("ok")}, {3, intTag(2)},
                              {4, intTag(9)}, {5, longTag(0)}, {6, longTag(1)}});
        for (const auto& [field, invalid] : {std::pair{3u, intTag(0)}, std::pair{3u, intTag(3)},
                 std::pair{4u, intTag(-1)}, std::pair{4u, intTag(10)},
                 std::pair{5u, longTag(-1)}, std::pair{6u, longTag(-1)}}) {
            peer.call("SEND", sid, {{1, stringTag(q)}, {2, wireText("reject")},
                                   {static_cast<unsigned char>(field), invalid}}, "invalid-argument");
        }
        peer.call("SESSION_CLOSE", sid);
        peer.call("RECEIVE", sid, {{1, stringTag(sub)}}, "invalid-handle");

        OperationsPeer malformed(fixture.port);
        malformed.start();
        auto wire = OperationsPeer::requestFrame("CONNECTION_START", {}, tmq(), "badlen");
        wire.replace(wire.find("content-length:6"), std::string_view("content-length:6").size(), "content-length:3");
        malformed.write(wire);
        EXPECT_EQ(malformed.read().diagnostic(), "ERROR syntax");
        malformed.expectEof();
    } catch (const RequiredOperationsUnsupported& error) {
        ADD_FAILURE() << error.what();
    }
}

// REQ-73-2
TEST(WireContractTest, NetworkAcknowledgeModes) {
    try {
        OperationsFixture fixture;
        OperationsPeer peer(fixture.port);
        peer.start();
        peer.call("CONNECTION_START");
        const auto other = peer.session("individual");
        for (const auto mode : {"client", "individual", "auto", "dups-ok", "transacted"}) {
            SCOPED_TRACE(mode);
            const auto sid = peer.session(mode);
            const auto q = peer.queue(sid, std::string("ack-first-") + mode);
            const auto q2 = peer.queue(sid, std::string("ack-second-") + mode);
            const auto sub = peer.consumer(sid, q);
            const auto sub2 = peer.consumer(sid, q2);
            const auto primary = peer.queue(other, std::string("ack-first-") + mode);
            const auto secondary = peer.queue(other, std::string("ack-second-") + mode);
            peer.sendText(other, primary, "first");
            peer.sendText(other, secondary, "second");
            const auto first = peer.receive(sid, sub).get("x-tinymq-ack");
            const auto second = peer.receive(sid, sub2).get("x-tinymq-ack");
            EXPECT_NE(first, second);
            peer.call("ACK_DELIVERY", other, {{1, stringTag(first)}}, "invalid-handle");
            if (mode != "transacted"sv) {
                peer.call("COMMIT", sid, {}, "invalid-argument");
                peer.call("ROLLBACK", sid, {}, "invalid-argument");
            }
            if (mode != "client"sv) {
                peer.call("ACK_SESSION", sid, {}, "invalid-argument");
            }
            if (mode == "client"sv || mode == "transacted"sv) {
                peer.call("ACK_DELIVERY", sid, {{1, stringTag(first)}}, "invalid-argument");
            }
            if (mode == "client"sv) {
                peer.call("ACK_SESSION", sid);
                peer.call("RECOVER", sid);
            } else if (mode == "transacted"sv) {
                peer.call("RECOVER", sid, {}, "invalid-argument");
                peer.call("ROLLBACK", sid);
                const auto redelivery = peer.receive(sid, sub);
                EXPECT_EQ(receivedText(redelivery.body), "first");
                EXPECT_EQ(receivedText(peer.receive(sid, sub2).body), "second");
                const auto staged = peer.queue(sid, "ack-forbidden-staged");
                const auto stagedReader = peer.consumer(other, peer.queue(other, "ack-forbidden-staged"));
                peer.sendText(sid, staged, "staged");
                peer.call("ACK_SESSION", sid, {}, "invalid-argument");
                peer.call("ACK_DELIVERY", sid, {{1, stringTag(redelivery.get("x-tinymq-ack"))}}, "invalid-argument");
                peer.call("RECOVER", sid, {}, "invalid-argument");
                peer.empty(other, stagedReader);
                peer.call("COMMIT", sid);
                const auto committed = peer.receive(other, stagedReader);
                EXPECT_EQ(receivedText(committed.body), "staged");
                peer.call("ACK_DELIVERY", other, {{1, stringTag(committed.get("x-tinymq-ack"))}});
            } else if (mode == "dups-ok"sv) {
                peer.call("ACK_DELIVERY", sid, {{1, listTag({stringTag(first), stringTag(first)})}}, "invalid-argument");
                peer.call("ACK_DELIVERY", sid, {{1, listTag({})}}, "invalid-argument");
                peer.call("ACK_DELIVERY", sid, {{1, listTag({stringTag(first), stringTag("18446744073709551615")})}},
                    "invalid-handle");
                std::vector<std::string> tokens{stringTag(first), stringTag(second)};
                for (int index = 0; index < 31; ++index) {
                    peer.sendText(other, primary, "batch", 1);
                    tokens.push_back(stringTag(peer.receive(sid, sub).get("x-tinymq-ack")));
                }
                peer.call("ACK_DELIVERY", sid, {{1, listTag(tokens)}}, "invalid-argument");
                peer.call("ACK_DELIVERY", sid, {{1, listTag(std::span(tokens).first(32))}});
                peer.call("ACK_DELIVERY", sid, {{1, listTag({tokens.back()})}});
                peer.call("RECOVER", sid);
            } else {
                for (const auto invalid : {"0", "007", "18446744073709551616"}) {
                    peer.call("ACK_DELIVERY", sid, {{1, stringTag(invalid)}}, "invalid-argument");
                }
                peer.call("ACK_DELIVERY", sid, {{1, stringTag(second)}});
                peer.call("RECOVER", sid);
                peer.call("ACK_DELIVERY", sid, {{1, stringTag(first)}}, "invalid-handle");
                const auto replay = peer.receive(sid, sub);
                EXPECT_EQ(receivedText(replay.body), "first");
                EXPECT_NE(replay.get("x-tinymq-ack"), first);
                peer.call("ACK_DELIVERY", sid, {{1, stringTag(replay.get("x-tinymq-ack"))}});
            }
            peer.empty(sid, sub);
            peer.empty(sid, sub2);
            peer.call("SESSION_CLOSE", sid);
        }

        const auto recoveryDst = peer.queue(other, "dropped-auto-ack");
        peer.sendText(other, recoveryDst, "retained");
        {
            OperationsPeer dropped(fixture.port);
            dropped.start();
            dropped.call("CONNECTION_START");
            const auto sid = dropped.session("auto");
            const auto dst = dropped.queue(sid, "dropped-auto-ack");
            const auto sub = dropped.consumer(sid, dst);
            EXPECT_EQ(receivedText(dropped.receive(sid, sub).body), "retained");
            dropped.socket.close();
        }
        const auto recoverySub = peer.consumer(other, recoveryDst);
        std::optional<PeerFrame> returned;
        const auto deadline = std::chrono::steady_clock::now() + kWait;
        do {
            const auto rid = peer.send("RECEIVE", other, {{1, stringTag(recoverySub)}});
            OperationsPeer::verifyReceipt(peer.read(), rid);
            auto next = peer.read();
            peer.verifyMessage(next, rid);
            if (!next.headers.contains("x-tinymq-result")) {
                returned = std::move(next);
                EXPECT_EQ(peer.terminal(rid).body, tmq({{1, intTag(1)}}));
                break;
            }
            EXPECT_EQ(next.body, tmq({{1, intTag(0)}}));
            std::this_thread::yield();
        } while (std::chrono::steady_clock::now() < deadline);
        ASSERT_TRUE(returned.has_value());
        EXPECT_EQ(receivedText(returned->body), "retained");
        peer.call("ACK_DELIVERY", other, {{1, stringTag(returned->get("x-tinymq-ack"))}});
    } catch (const RequiredOperationsUnsupported& error) {
        ADD_FAILURE() << error.what();
    }
}

// REQ-73-2
TEST(WireContractTest, NetworkOperationMatrix) {
    try {
        OperationsFixture fixture;
        OperationsPeer owner(fixture.port);
        owner.start();
        owner.call("CLIENT_ID_SET", {}, {{1, stringTag("")}}, "invalid-argument");
        owner.call("CLIENT_ID_SET", {}, {{1, stringTag("matrix")}});
        const auto sid = owner.session();
        const auto other = owner.session("individual");
        owner.call("CLIENT_ID_SET", {}, {{1, stringTag("again")}}, "failed");

        OperationsPeer late(fixture.port);
        late.start();
        const auto lateSid = late.session();
        late.call("CLIENT_ID_SET", {}, {{1, stringTag("late")}}, "failed");
        late.call("CONNECTION_START");

        const auto q = owner.queue(sid, "matrix-queue");
        const auto topic = wireString(wireValue(owner.destination(sid, "topic", "matrix-topic").body, 1));
        owner.call("SUBSCRIBE", sid, {{1, stringTag(q)}, {2, stringTag("durable")}}, "invalid-argument");
        owner.call("SUBSCRIBE", sid, {{1, stringTag(topic)}, {2, stringTag("queue")}}, "invalid-argument");
        owner.call("SUBSCRIBE", sid, {{1, stringTag(q)}, {2, stringTag("queue")}, {3, stringTag("a =")}}, "invalid-argument");
        owner.call("SUBSCRIBE", sid, {{1, stringTag(topic)}, {2, stringTag("durable")}, {4, stringTag("bad name")}},
            "invalid-argument");
        const auto selector = owner.call("SUBSCRIBE", sid, {{1, stringTag(q)}, {2, stringTag("queue")},
            {3, stringTag("JMSPriority >= 7")}});
        const auto selected = wireString(wireValue(selector.body, 1));
        owner.call("SEND", sid, {{1, stringTag(q)}, {2, wireText("selected")}, {3, intTag(1)}, {4, intTag(7)}});
        owner.call("CONNECTION_STOP");
        owner.empty(sid, selected);
        owner.call("CONNECTION_START");
        EXPECT_EQ(receivedText(owner.receive(sid, selected).body), "selected");
        owner.call("ACK_SESSION", sid);
        owner.call("SUBSCRIPTION_CLOSE", sid, {{1, stringTag(selected)}});

        const auto enabled = tagged(1, 1, 1);
        const auto disabled = tagged(1, 0, 1);
        owner.call("SUBSCRIBE", sid, {{1, stringTag(q)}, {2, stringTag("queue")}, {5, disabled}}, "invalid-argument");
        for (const auto kind : {"shared", "shared-durable"}) {
            SCOPED_TRACE(kind);
            owner.call("SUBSCRIBE", sid,
                {{1, stringTag(topic)}, {2, stringTag(kind)}, {4, stringTag("matrix-shared")}, {5, disabled}},
                "invalid-argument");
        }
        const auto subscribeTopic = [&](const std::string& noLocal) {
            return wireString(wireValue(owner.call("SUBSCRIBE", sid,
                {{1, stringTag(topic)}, {2, stringTag("topic")}, {5, noLocal}}).body, 1));
        };
        const auto sameConnection = subscribeTopic(disabled);
        const auto foreignOnly = subscribeTopic(enabled);
        const auto shared = wireString(wireValue(owner.call("SUBSCRIBE", sid,
            {{1, stringTag(topic)}, {2, stringTag("shared")}, {4, stringTag("matrix-shared")}}).body, 1));
        owner.sendText(sid, topic, "same connection");
        EXPECT_EQ(receivedText(owner.receive(sid, sameConnection).body), "same connection");
        EXPECT_EQ(receivedText(owner.receive(sid, shared).body), "same connection");
        owner.empty(sid, foreignOnly);
        const auto lateTopic = wireString(wireValue(late.destination(lateSid, "topic", "matrix-topic").body, 1));
        late.sendText(lateSid, lateTopic, "foreign connection");
        EXPECT_EQ(receivedText(owner.receive(sid, foreignOnly).body), "foreign connection");
        owner.call("ACK_SESSION", sid);
        for (const auto& handle : {sameConnection, foreignOnly, shared}) {
            owner.call("SUBSCRIPTION_CLOSE", sid, {{1, stringTag(handle)}});
        }

        for (const auto type : {"durable", "shared-durable"}) {
            SCOPED_TRACE(type);
            const auto name = stringTag(type);
            const auto reply = owner.call("SUBSCRIBE", sid,
                {{1, stringTag(topic)}, {2, stringTag(type)}, {4, name}});
            const auto handle = wireString(wireValue(reply.body, 1));
            owner.call("UNSUBSCRIBE", sid, {{1, name}}, "failed");
            owner.sendText(sid, topic, type);
            EXPECT_EQ(receivedText(owner.receive(sid, handle).body), type);
            owner.call("ACK_SESSION", sid);
            owner.call("SUBSCRIPTION_CLOSE", sid, {{1, stringTag(handle)}});
            owner.call("UNSUBSCRIBE", sid, {{1, name}, {2, stringTag(topic)}}, "invalid-argument");
            owner.call("UNSUBSCRIBE", sid, {{1, name}});
            owner.call("UNSUBSCRIBE", sid, {{1, name}}, "failed");
        }

        const auto temporary = owner.destination(sid, "tmp-queue");
        const auto temp = wireString(wireValue(temporary.body, 1));
        const auto uri = wireString(wireValue(temporary.body, 2));
        const auto resolved = owner.call("DESTINATION_RESOLVE", other, {{1, stringTag(uri)}});
        const auto ownerReference = wireString(wireValue(resolved.body, 1));
        const auto foreign = late.call("DESTINATION_RESOLVE", lateSid, {{1, stringTag(uri)}});
        const auto foreignReference = wireString(wireValue(foreign.body, 1));
        late.call("SUBSCRIBE", lateSid, {{1, stringTag(foreignReference)}, {2, stringTag("queue")}}, "invalid-handle");
        const auto ownerSub = owner.consumer(other, ownerReference);
        late.sendText(lateSid, foreignReference, "reply");
        EXPECT_EQ(receivedText(owner.receive(other, ownerSub).body), "reply");
        owner.call("SUBSCRIPTION_CLOSE", other, {{1, stringTag(ownerSub)}});
        const auto qSub = owner.consumer(sid, q);
        const auto lateQueue = late.queue(lateSid, "matrix-queue");
        late.call("SEND", lateSid, {{1, stringTag(lateQueue)},
            {2, envelope(1, stringTag("existing"), {{2, stringTag(uri)}})}});
        owner.call("DESTINATION_DELETE", sid, {{1, stringTag(temp)}});
        owner.call("DESTINATION_RESOLVE", other, {{1, stringTag(uri)}}, "invalid-handle");
        owner.call("DESTINATION_RESOLVE", other, {{1, stringTag("queue:matrix-queue")}}, "invalid-argument");
        owner.call("SEND", sid, {{1, stringTag(q)}, {2, envelope(1, stringTag("deleted"), {{2, stringTag(uri)}})}});
        for (const auto body : {"existing", "deleted"}) {
            const auto received = owner.receive(sid, qSub);
            const auto env = wireValue(received.body, 2);
            EXPECT_EQ(wireString(MessageBody(env).headers.at(2)), uri);
            EXPECT_EQ(receivedText(received.body), body);
        }
        owner.call("ACK_SESSION", sid);

        const auto temporaryTopic = owner.destination(sid, "tmp-topic");
        const auto ownTopicHandle = wireString(wireValue(temporaryTopic.body, 1));
        const auto temporaryTopicUri = wireString(wireValue(temporaryTopic.body, 2));
        const auto resolvedTopic = [&](OperationsPeer& peer, std::string_view session) {
            return wireString(wireValue(peer.call("DESTINATION_RESOLVE", session,
                {{1, stringTag(temporaryTopicUri)}}).body, 1));
        };
        const auto ownTopic = resolvedTopic(owner, other);
        const auto foreignTopic = resolvedTopic(late, lateSid);
        late.call("SUBSCRIBE", lateSid, {{1, stringTag(foreignTopic)}, {2, stringTag("topic")}}, "invalid-handle");
        const auto temporarySub = owner.consumer(other, ownTopic, "topic");
        late.sendText(lateSid, foreignTopic, "temporary topic");
        const auto publication = owner.receive(other, temporarySub);
        EXPECT_EQ(receivedText(publication.body), "temporary topic");
        owner.call("ACK_DELIVERY", other, {{1, stringTag(publication.get("x-tinymq-ack"))}});
        owner.call("SUBSCRIPTION_CLOSE", other, {{1, stringTag(temporarySub)}});
        owner.call("DESTINATION_DELETE", sid, {{1, stringTag(ownTopicHandle)}});
        late.call("DESTINATION_RESOLVE", lateSid, {{1, stringTag(temporaryTopicUri)}}, "invalid-handle");

        for (const auto& [name, address] : {std::pair{"A\0B"sv, "queue:A%00B"sv},
                                           std::pair{"A%00B"sv, "queue:A%2500B"sv}}) {
            const auto resolvedName = owner.destination(sid, "queue", name);
            const auto destination = wireString(wireValue(resolvedName.body, 1));
            EXPECT_EQ(wireString(wireValue(resolvedName.body, 2)), address);
            const auto sub = owner.consumer(sid, destination);
            owner.sendText(sid, destination, name);
            const auto delivered = owner.receive(sid, sub);
            const auto env = wireValue(delivered.body, 2);
            EXPECT_EQ(delivered.get("x-tinymq-destination"), address);
            EXPECT_EQ(wireString(MessageBody(env).headers.at(4)), address);
            EXPECT_EQ(receivedText(delivered.body), name);
            owner.call("ACK_SESSION", sid);
            owner.call("SUBSCRIPTION_CLOSE", sid, {{1, stringTag(sub)}});
            owner.call("DESTINATION_CLOSE", sid, {{1, stringTag(destination)}});
        }
        owner.call("SEND", sid, {{1, stringTag(q)},
            {2, envelope(1, stringTag("bad address"), {{2, stringTag("tmp-queue:x%3a")}})}}, "invalid-argument");
        const auto tx = owner.session("transacted");
        const auto txDestination = owner.queue(tx, "matrix-queue");
        owner.sendText(tx, txDestination, "rolled back");
        owner.call("ROLLBACK", tx);
        owner.empty(sid, qSub);
        owner.call("SESSION_CLOSE", tx);
        owner.call("SESSION_CLOSE", sid);
        owner.call("RECEIVE", sid, {{1, stringTag(qSub)}}, "invalid-handle");
    } catch (const RequiredOperationsUnsupported& error) {
        ADD_FAILURE() << error.what();
    }
}

// REQ-73-2
TEST(WireContractTest, CommandAdmissionAndBudget) {
    try {
        OperationEvents events;
        ManualClock clock;
        ScriptedWriter writer;
        std::atomic_size_t actualPair{0};
        std::atomic_size_t limitedPair{0};
        writer.allow(std::numeric_limits<std::size_t>::max());
        auto limits = operationLimits();
        limits.heartbeat_send = 10ms;
        OperationsFixture fixture(limits, [&](BrokerDependencies& deps) {
            deps.clock = [&] { return clock.now(); };
            deps.writer = [&](StreamSocket& socket, std::span<const std::byte> data) { return writer.write(socket, data); };
            deps.observe_operations = [&](auto event) { events.observe(event); };
            deps.clamp_busy_budget = [&](std::uint64_t, std::string_view rid, std::size_t room, std::size_t pairBytes) {
                if (rid == "refused") {
                    actualPair.store(pairBytes);
                }
                if (rid == "clamped" && pairBytes > 0) {
                    limitedPair.store(pairBytes);
                    return std::min(room, pairBytes - 1);
                }
                return room;
            };
        });
        ReleaseOperations release{events};
        OperationsPeer peer(fixture.port);
        peer.start("0,10");
        peer.call("CONNECTION_START");
        const auto sid = peer.session("individual");
        const auto q = peer.queue(sid, "busy");
        const auto sub = peer.consumer(sid, q);
        peer.sendText(sid, q, "next");
        events.hold("held");
        peer.write(OperationsPeer::requestFrame("RECEIVE", sid, tmq({{1, stringTag(sub)}}), "held"));
        OperationsPeer::verifyReceipt(peer.read(), "held");
        ASSERT_TRUE(events.wait(Point::before_core, "held"));

        peer.call("RECEIVE", "18446744073709551615", {{1, stringTag(sub)}}, "invalid-handle");
        peer.call("ACK_DELIVERY", sid, {{1, stringTag("18446744073709551615")}}, "invalid-handle");
        writer.allow(receipt("refused").size() + 1);
        peer.write(OperationsPeer::requestFrame("CONNECTION_STOP", {}, tmq(), "refused"));
        const auto refusedReceipt = peer.read();
        OperationsPeer::verifyReceipt(refusedReceipt, "refused");
        const auto prefix = peer.take(1);
        ASSERT_EQ(prefix, "M");
        clock.advance(10ms, fixture.server);
        events.release("held");
        ASSERT_TRUE(events.wait(Point::completion_retired, "held"));
        writer.allow(std::numeric_limits<std::size_t>::max());
        fixture.server.notifyClockChanged();
        peer.prepend(prefix);
        const auto busy = peer.terminal("refused", "busy");
        EXPECT_EQ(busy.body, tmq());
        EXPECT_EQ(actualPair.load(), refusedReceipt.raw.size() + busy.raw.size());
        const auto delivery = peer.delivery("held", sid, sub);
        EXPECT_EQ(receivedText(delivery.body), "next");
        EXPECT_EQ(peer.terminal("held").body, tmq({{1, intTag(1)}}));
        ASSERT_TRUE(clock.observeClockAtCurrentTime(fixture.server));
        clock.advance(10ms, fixture.server);
        EXPECT_EQ(peer.take(1), "\n");
        peer.call("ACK_DELIVERY", sid, {{1, stringTag(delivery.get("x-tinymq-ack"))}});

        writer.allow(receipt("queued").size());
        peer.write(OperationsPeer::requestFrame("SEND", sid,
            tmq({{1, stringTag(q)}, {2, wireText("committed")}}), "queued"));
        OperationsPeer::verifyReceipt(peer.read(), "queued");
        ASSERT_TRUE(events.wait(Point::completion_retired, "queued"));
        peer.write(OperationsPeer::requestFrame("CONNECTION_STOP", {}, tmq(), "clamped"));
        peer.expectEof();
        EXPECT_GT(limitedPair.load(), 0u);

        writer.allow(std::numeric_limits<std::size_t>::max());
        fixture.server.notifyClockChanged();
        OperationsPeer observer(fixture.port);
        observer.start();
        observer.call("CONNECTION_START");
        const auto observation = observer.session();
        const auto persistent = observer.queue(observation, "busy");
        EXPECT_EQ(receivedText(observer.receive(observation, observer.consumer(observation, persistent)).body), "committed");

        std::vector<std::unique_ptr<OperationsPeer>> active;
        for (unsigned i = 0; i < 4; ++i) {
            auto client = std::make_unique<OperationsPeer>(fixture.port);
            client->start();
            const auto id = "worker-" + std::to_string(i);
            events.hold(id);
            client->write(OperationsPeer::requestFrame("CONNECTION_START", {}, tmq(), id));
            OperationsPeer::verifyReceipt(client->read(), id);
            ASSERT_TRUE(events.wait(Point::before_core, id));
            active.push_back(std::move(client));
        }
        OperationsPeer fifth(fixture.port);
        fifth.start();
        fifth.call("CONNECTION_START", {}, {}, "busy");
        events.release("worker-0");
        ASSERT_TRUE(events.wait(Point::completion_retired, "worker-0"));
        active[0]->terminal("worker-0");
        fifth.call("CONNECTION_START");
        events.releaseAll();
        for (unsigned i = 1; i < active.size(); ++i) {
            active[i]->terminal("worker-" + std::to_string(i));
        }
    } catch (const RequiredOperationsUnsupported& error) {
        ADD_FAILURE() << error.what();
    }
}

std::string browse(OperationsPeer& peer, std::string_view sid, std::string_view q) {
    return wireString(wireValue(peer.call("BROWSE_OPEN", sid, {{1, stringTag(q)}}).body, 1));
}

PeerFrame browseNext(OperationsPeer& peer, std::string_view sid, std::string_view browser) {
    return peer.call("BROWSE_NEXT", sid, {{1, stringTag(browser)}});
}

void closeBrowse(OperationsPeer& peer, std::string_view sid, std::string_view browser) {
    peer.call("BROWSE_CLOSE", sid, {{1, stringTag(browser)}});
}

void seedLocal(Exchange& exchange, std::string_view queue, std::string value,
               Message::Reliability mode = Message::PERSISTENT) {
    Connection connection(exchange);
    auto& session = connection.createSession();
    auto producer = session.createProducer(session.createDestination(destination::Queue, std::string(queue)));
    producer->setDisableMessageID(true);
    producer->send(session.createTextMessage(std::move(value), mode));
}

enum class FinishMode { stopped, earlyDisconnect, lateDisconnect, flushTimeout };

class CommitBarrier {
public:
    CommitBarrier() : callback_([this] {
        std::unique_lock lock(mutex_);
        ready_ = true;
        changed_.notify_all();
        changed_.wait(lock, [&] { return released_; });
    }) { internal::observeCommitPreparation(&callback_); }

    ~CommitBarrier() {
        release();
        internal::observeCommitPreparation(nullptr);
    }

    bool await() {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, kWait, [&] { return ready_; });
    }

    void release() {
        const std::lock_guard lock(mutex_);
        released_ = true;
        changed_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool ready_ = false;
    bool released_ = false;
    std::function<void()> callback_;
};

struct ReleaseCommit { CommitBarrier& barrier; ~ReleaseCommit() { barrier.release(); } };

std::vector<std::string> storedMessages(const std::string& path, std::string_view queue) {
    Exchange exchange{Poco::Path(path)};
    Connection connection(exchange);
    connection.start();
    auto& reader = connection.createSession();
    auto consumer = reader.createConsumer(reader.createDestination(destination::Queue, std::string(queue)));
    std::vector<std::string> messages;
    while (const auto message = Message::As<TextMessage>(consumer->receiveNoWait())) {
        messages.push_back(message->text());
    }
    return messages;
}

void checkCommitCompletion(FinishMode mode) {
    OperationsStorage storage;
    {
        ManualClock clock;
        ScriptedWriter writer;
        OperationEvents events;
        writer.allow(std::numeric_limits<std::size_t>::max());
        CommitBarrier barrier;
        BrokerServer server(operationLimits(), OperationsFixture::dependencies(
            std::make_shared<Exchange>(Poco::Path(storage.path)), [&](BrokerDependencies& deps) {
                deps.clock = [&] { return clock.now(); };
                deps.writer = [&](StreamSocket& socket, std::span<const std::byte> data) { return writer.write(socket, data); };
                deps.observe_operations = [&](auto event) { events.observe(event); };
            }));
        const auto port = server.startLoopback();
        ReleaseCommit release{barrier};
        OperationsPeer peer(port);
        peer.start();
        const auto tx = peer.session("transacted");
        const auto q = peer.queue(tx, "commit-close");
        peer.sendText(tx, q, "committed");
        writer.allow(receipt("closing-commit").size());
        peer.write(OperationsPeer::requestFrame("COMMIT", tx, tmq(), "closing-commit"));
        OperationsPeer::verifyReceipt(peer.read(), "closing-commit");
        ASSERT_TRUE(barrier.await());
        if (mode == FinishMode::stopped) {
            auto done = std::async(std::launch::async, [&] { server.stop(); });
            ReleaseCommit stopRelease{barrier};
            peer.expectEof();
            EXPECT_FALSE(connectPeer(port).has_value());
            EXPECT_EQ(done.wait_for(0ms), std::future_status::timeout);
            barrier.release();
            ASSERT_EQ(done.wait_for(kWait), std::future_status::ready);
            done.get();
        } else {
            if (mode == FinishMode::lateDisconnect) {
                barrier.release();
                ASSERT_TRUE(events.wait(Point::completion_retired, "closing-commit"));
            }
            peer.write(kDisconnect);
            ASSERT_TRUE(events.wait(Point::disconnect_cutoff, "s"));
            if (mode != FinishMode::lateDisconnect) {
                barrier.release();
                ASSERT_TRUE(events.wait(Point::completion_retired, "closing-commit"));
            }
            if (mode == FinishMode::flushTimeout) {
                clock.advance(operationLimits().flush, server);
            } else {
                writer.allow(std::numeric_limits<std::size_t>::max());
                server.notifyClockChanged();
                if (mode == FinishMode::lateDisconnect) {
                    EXPECT_EQ(peer.terminal("closing-commit").body, tmq());
                }
                OperationsPeer::verifyReceipt(peer.read(), "s");
            }
            peer.expectEof();
        }
    }
    EXPECT_EQ(storedMessages(storage.path, "commit-close"), (std::vector<std::string>{"committed"}));
}

// REQ-73-2
TEST(WireContractTest, BoundedBrowseAndStop) {
    try {
        OperationsFixture fixture;
        OperationsPeer peer(fixture.port);
        peer.start();
        peer.call("CONNECTION_START");
        const auto sid = peer.session();
        const auto q = peer.queue(sid, "browse");
        const auto sub = peer.consumer(sid, q);
        peer.sendText(sid, q, "first");
        peer.sendText(sid, q, "second");
        const auto browser = browse(peer, sid, q);
        EXPECT_EQ(receivedText(browseNext(peer, sid, browser).body), "first");
        EXPECT_EQ(receivedText(browseNext(peer, sid, browser).body), "second");
        for (int replay = 0; replay < 2; ++replay) {
            EXPECT_EQ(browseNext(peer, sid, browser).body, tmq({{1, intTag(0)}}));
        }
        closeBrowse(peer, sid, browser);
        peer.call("BROWSE_NEXT", sid, {{1, stringTag(browser)}}, "invalid-handle");
        auto inspect = [&](int count, bool redelivered) {
            const auto b = browse(peer, sid, q);
            const auto record = wireValue(browseNext(peer, sid, b).body, 2);
            const MessageBody body(record);
            EXPECT_EQ(body.headers.at(11), tagged(1, redelivered, 1));
            EXPECT_EQ(body.headers.at(12), intTag(count));
            closeBrowse(peer, sid, b);
        };
        inspect(1, false);
        EXPECT_EQ(receivedText(peer.receive(sid, sub).body), "first");
        peer.call("RECOVER", sid);
        inspect(2, true);
        const auto delivered = wireValue(peer.receive(sid, sub).body, 2);
        EXPECT_EQ(MessageBody(delivered).headers.at(12), intTag(2));
        peer.call("ACK_SESSION", sid);

        const auto full = peer.queue(sid, "browse-full");
        for (int i = 0; i < 16; ++i) {
            peer.sendText(sid, full, "record", 1);
        }
        closeBrowse(peer, sid, browse(peer, sid, full));
        peer.sendText(sid, full, "one record too many", 1);
        peer.call("BROWSE_OPEN", sid, {{1, stringTag(full)}}, "limit");

        for (const auto mode : {FinishMode::stopped, FinishMode::earlyDisconnect,
                               FinishMode::lateDisconnect, FinishMode::flushTimeout}) {
            SCOPED_TRACE(static_cast<int>(mode));
            ASSERT_NO_FATAL_FAILURE(checkCommitCompletion(mode));
        }
    } catch (const RequiredOperationsUnsupported& error) {
        ADD_FAILURE() << error.what();
    }
}

// REQ-73-2
TEST(WireContractTest, OperationsResourceLimits) {
    try {
        OperationsFixture fixture;
        OperationsPeer peer(fixture.port);
        peer.start();
        auto next = std::numeric_limits<std::uint64_t>::max() - 1;
        EXPECT_EQ(internal::nextOperationsId(next), std::numeric_limits<std::uint64_t>::max() - 1);
        EXPECT_EQ(internal::nextOperationsId(next), std::numeric_limits<std::uint64_t>::max());
        EXPECT_FALSE(internal::nextOperationsId(next).has_value());
        EXPECT_FALSE(internal::nextOperationsId(next).has_value());

        peer.call("CONNECTION_START");
        const auto sid = peer.session("individual");
        const auto q = peer.queue(sid, "size-boundary");
        const auto sub = peer.consumer(sid, q);
        const auto checkSized = [&](std::string_view body, std::string_view result) {
            const auto id = peer.makeId();
            peer.write(OperationsPeer::requestFrame("SEND", sid, body, id));
            peer.finish(id, result);
        };
        const auto emptySend = tmq({{1, stringTag(q)}, {2, wireText("")}});
        const auto fullBody = tmq({{1, stringTag(q)}, {2, wireText(std::string(65536 - emptySend.size(), 's'))}});
        ASSERT_EQ(fullBody.size(), 65536u);
        checkSized(fullBody, "ok");
        {
            OperationsPeer tooLarge(fixture.port);
            tooLarge.start();
            const auto shortSession = tooLarge.session();
            const auto shortQueue = tooLarge.queue(shortSession, "input-boundary");
            const auto overhead = tmq({{1, stringTag(shortQueue)}, {2, wireText("")}}).size();
            const auto body = tmq({{1, stringTag(shortQueue)}, {2, wireText(std::string(65537 - overhead, 'x'))}});
            ASSERT_EQ(body.size(), 65537u);
            tooLarge.write(OperationsPeer::requestFrame("SEND", shortSession, body, "over"));
            EXPECT_EQ(tooLarge.read().diagnostic(), "ERROR limit");
            tooLarge.expectEof();
        }
        {
            OperationsPeer tooManyHeaders(fixture.port);
            tooManyHeaders.start();
            tooManyHeaders.write(OperationsPeer::requestFrame("CONNECTION_START", {}, tmq(), "metadata",
                "a:" + std::string(1016, 'x') + "\nb:" + std::string(1016, 'x') + "\n"));
            EXPECT_EQ(tooManyHeaders.read().diagnostic(), "ERROR limit");
            tooManyHeaders.expectEof();
        }
        peer.call("RECEIVE", sid, {{1, stringTag(sub)}}, "limit");

        const auto outputs = peer.queue(sid, "socket-size-boundary");
        const auto outputSub = peer.consumer(sid, outputs);
        seedLocal(*fixture.exchange, "socket-size-boundary", "x");
        const auto probe = peer.receive(sid, outputSub);
        const auto overhead = probe.body.size() - 1;
        ASSERT_LT(overhead, 65536u);
        peer.call("ACK_DELIVERY", sid, {{1, stringTag(probe.get("x-tinymq-ack"))}});
        seedLocal(*fixture.exchange, "socket-size-boundary", std::string(65536 - overhead, 'a'));
        const auto exact = peer.receive(sid, outputSub);
        EXPECT_EQ(exact.body.size(), 65536u);
        peer.call("ACK_DELIVERY", sid, {{1, stringTag(exact.get("x-tinymq-ack"))}});
        seedLocal(*fixture.exchange, "socket-size-boundary", std::string(65537 - overhead, 'b'));
        seedLocal(*fixture.exchange, "socket-size-boundary", "behind first entry");
        peer.call("RECEIVE", sid, {{1, stringTag(outputSub)}}, "limit");
        peer.call("RECEIVE", sid, {{1, stringTag(outputSub)}}, "limit");

        {
            Connection local(*fixture.exchange);
            local.start();
            auto& reader = local.createSession();
            const auto delivered = reader.createConsumer(reader.createDestination(
                destination::Queue, "socket-size-boundary"))->receiveNoWait();
            const auto oversized = Message::As<TextMessage>(delivered);
            ASSERT_NE(oversized, nullptr);
            EXPECT_EQ(oversized->text().size(), 65537 - overhead);
            EXPECT_EQ(oversized->jmsHeaders.jmsDeliveryCount(), 1);
        }
        const auto nextMessage = peer.receive(sid, outputSub);
        EXPECT_EQ(receivedText(nextMessage.body), "behind first entry");
        peer.call("ACK_DELIVERY", sid, {{1, stringTag(nextMessage.get("x-tinymq-ack"))}});

        const auto browseDst = peer.queue(sid, "browse-size-boundary");
        const auto browseSub = peer.consumer(sid, browseDst);
        seedLocal(*fixture.exchange, "browse-size-boundary", "x");
        const auto small = browse(peer, sid, browseDst);
        const auto browseOverhead = browseNext(peer, sid, small).body.size() - 1;
        ASSERT_LT(browseOverhead, 65536u);
        closeBrowse(peer, sid, small);
        const auto single = peer.receive(sid, browseSub);
        peer.call("ACK_DELIVERY", sid, {{1, stringTag(single.get("x-tinymq-ack"))}});
        seedLocal(*fixture.exchange, "browse-size-boundary", std::string(65536 - browseOverhead, 'c'));
        const auto exactBrowser = browse(peer, sid, browseDst);
        EXPECT_EQ(browseNext(peer, sid, exactBrowser).body.size(), 65536u);
        closeBrowse(peer, sid, exactBrowser);
        const auto popped = peer.receive(sid, browseSub);
        peer.call("ACK_DELIVERY", sid, {{1, stringTag(popped.get("x-tinymq-ack"))}});
        seedLocal(*fixture.exchange, "browse-size-boundary", std::string(65537 - browseOverhead, 'd'));
        peer.call("BROWSE_OPEN", sid, {{1, stringTag(browseDst)}}, "limit");

        const std::string fullDelivery(65536 - overhead, 't');
        for (int i = 0; i < 65; ++i) {
            seedLocal(*fixture.exchange, "socket-size-boundary", fullDelivery, Message::NOT_PERSISTENT);
        }
        std::set<std::string> tokens;
        std::size_t retained = 0;
        for (int i = 0; i < 64; ++i) {
            const auto message = peer.receive(sid, outputSub);
            EXPECT_EQ(message.body.size(), 65536u);
            retained += message.body.size();
            EXPECT_TRUE(tokens.insert(message.get("x-tinymq-ack")).second);
        }
        EXPECT_EQ(retained, 4u * 1024 * 1024);
        peer.call("RECEIVE", sid, {{1, stringTag(outputSub)}}, "limit");
        peer.call("ACK_DELIVERY", sid, {{1, stringTag(*tokens.begin())}});
        const auto afterAck = peer.receive(sid, outputSub);
        EXPECT_EQ(afterAck.body.size(), 65536u);
        EXPECT_EQ(receivedText(afterAck.body), fullDelivery);

        OperationsPeer handles(fixture.port);
        handles.start();
        const auto receiving = handles.session();
        for (unsigned i = 0; i < 128; ++i) {
            handles.queue(receiving, "handle-" + std::to_string(i));
        }
        handles.call("DESTINATION_OPEN", receiving, {{1, stringTag("queue")}, {2, stringTag("over")}}, "limit");
        for (int i = 0; i < 31; ++i) {
            const auto more = handles.session();
            handles.call("SESSION_CLOSE", more);
        }
        handles.call("SESSION_OPEN", {}, {{1, stringTag("client")}}, "limit");
    } catch (const RequiredOperationsUnsupported& error) {
        ADD_FAILURE() << error.what();
    }
}

std::optional<double> peakRssBytes() {
#if defined(_WIN32)
    return std::nullopt;
#else
    struct rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return std::nullopt;
    }
#if defined(__APPLE__)
    return static_cast<double>(usage.ru_maxrss);
#else
    return static_cast<double>(usage.ru_maxrss) * 1024.0;
#endif
#endif
}

void WireHandshakeProfile(benchmark::State& state) {
    constexpr std::size_t warmupCount = 1000;
    constexpr std::size_t measuredCount = 10000;
    const auto input = handshake("receipt:r\n");
    const auto connectedAndReceipt = std::string(kConnected) + receipt("r");
    BrokerServer server(quietLimits());
    std::uint16_t port{};
    try {
        port = server.startLoopback();
    } catch (const Poco::Exception&) {
        state.SkipWithError("WireHandshakeProfile could not start its loopback listener");
        return;
    }
    auto roundTrip = [&] {
        auto peer = connectPeer(port);
        if (!peer.has_value() || !peerExchange(*peer, input, connectedAndReceipt) ||
            !writePeer(*peer, kDisconnect)) {
            return false;
        }
        const auto response = readClosed(*peer);
        return response.closed && response.data == kReceipt;
    };

    std::vector<double> wallMicros;
    wallMicros.reserve(measuredCount);
    double elapsedSeconds = 0;
    double cpuNsPerOperation = 0;
    std::size_t errors = 0;
    for (auto iteration : state) {
        (void)iteration;
        state.PauseTiming();
        for (std::size_t index = 0; index < warmupCount; ++index) {
            if (!roundTrip()) {
                ++errors;
                break;
            }
        }
        state.ResumeTiming();
        if (errors != 0) {
            break;
        }

        const auto cpuStart = std::clock();
        const auto wallStart = std::chrono::steady_clock::now();
        for (std::size_t index = 0; index < measuredCount; ++index) {
            const auto start = std::chrono::steady_clock::now();
            if (!roundTrip()) {
                ++errors;
                break;
            }
            const auto elapsed = std::chrono::steady_clock::now() - start;
            wallMicros.push_back(std::chrono::duration<double, std::micro>(elapsed).count());
        }
        elapsedSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count();
        const auto cpuEnd = std::clock();
        if (cpuStart != static_cast<std::clock_t>(-1) && cpuEnd >= cpuStart) {
            cpuNsPerOperation = (static_cast<double>(cpuEnd - cpuStart) * 1e9) /
                (CLOCKS_PER_SEC * static_cast<double>(measuredCount));
        } else {
            ++errors;
        }
    }
    state.counters["errors"] = static_cast<double>(errors);
    state.counters["connections"] = static_cast<double>(wallMicros.size());
    if (errors != 0 || wallMicros.size() != measuredCount || elapsedSeconds <= 0) {
        state.SkipWithError("WireHandshakeProfile did not complete every handshake and disconnect");
        return;
    }
    const auto rss = peakRssBytes();
    if (!rss.has_value()) {
        state.SkipWithError("WireHandshakeProfile cannot observe peak RSS on this host");
        return;
    }
    std::sort(wallMicros.begin(), wallMicros.end());
    state.counters["cpu_ns_per_connection"] = cpuNsPerOperation;
    state.counters["connections_per_second"] = static_cast<double>(measuredCount) / elapsedSeconds;
    state.counters["p95_round_trip_us"] = wallMicros[measuredCount * 95 / 100 - 1];
    state.counters["p99_round_trip_us"] = wallMicros[measuredCount * 99 / 100 - 1];
    state.counters["peak_rss_bytes"] = *rss;
}

BENCHMARK(WireHandshakeProfile)->Iterations(1)->MeasureProcessCPUTime()->UseRealTime();

enum class CrashOperation { commit, send, acknowledge, staged };

struct CrashCase {
    CrashOperation operation;
    bool after;
    std::optional<int> mode;
};

class TestEnvironment {
public:
    TestEnvironment(const char* name, const std::string& value)
        : name_(name), previous_(Poco::Environment::get(name, "")) {
        Poco::Environment::set(name_, value);
    }
    ~TestEnvironment() { Poco::Environment::set(name_, previous_); }

private:
    const char* name_;
    std::string previous_;
};

void crashAtOperation(const std::string& path, CrashCase scenario) {
    OperationEvents events;
    ScriptedWriter writer;
    writer.allow(std::numeric_limits<std::size_t>::max());
    const auto exchange = std::make_shared<Exchange>(Poco::Path(path));
    BrokerServer server(operationLimits(), OperationsFixture::dependencies(exchange, [&](BrokerDependencies& deps) {
        deps.writer = [&](StreamSocket& socket, std::span<const std::byte> data) { return writer.write(socket, data); };
        deps.observe_operations = [&](internal::WireOperationTestEvent event) {
            const bool target = event.receipt_id == "crash-wire";
            events.observe(event);
            if (!target || scenario.operation == CrashOperation::commit) {
                return;
            }
            if ((!scenario.after && event.point == Point::before_core) ||
                (scenario.after && event.point == Point::completion_retired && event.result_ok)) {
                std::_Exit(72);
            }
        };
    }));
    ReleaseOperations release{events};
    OperationsPeer peer(server.startLoopback());
    peer.start();
    peer.call("CONNECTION_START");

    const bool transactional = scenario.operation == CrashOperation::commit ||
        scenario.operation == CrashOperation::staged;
    const auto sid = peer.session(transactional ? "transacted" : "individual");
    const auto q = peer.queue(sid, "crash-queue");
    auto request = [&](std::string_view operation, WireFields fields = {}) {
        return OperationsPeer::requestFrame(operation, sid, tmq(fields), "crash-wire");
    };
    std::string input;
    switch (scenario.operation) {
    case CrashOperation::commit:
        peer.sendText(sid, q, "persistent", 2);
        peer.sendText(sid, q, "nonpersistent", 1);
        input = request("COMMIT");
        break;
    case CrashOperation::acknowledge: {
        const auto sub = peer.consumer(sid, q);
        peer.sendText(sid, q, "acknowledged", scenario.mode.value_or(2));
        const auto message = peer.receive(sid, sub);
        wireRequire(receivedText(message.body) == "acknowledged", "crash input was not delivered");
        input = request("ACK_DELIVERY", {{1, stringTag(message.get("x-tinymq-ack"))}});
        break;
    }
    case CrashOperation::send:
    case CrashOperation::staged:
        if (scenario.mode.has_value()) {
            input = request("SEND", {{1, stringTag(q)}, {2, wireText("sent")}, {3, intTag(*scenario.mode)}});
        } else {
            input = request("SEND", {{1, stringTag(q)}, {2, wireText("sent")}});
        }
        break;
    }
    TestEnvironment crash("TINY_MQ_TEST_CRASH", scenario.operation == CrashOperation::commit ?
        (scenario.after ? "commit:after-decision" : "commit:before-decision") : "");
    events.hold("crash-wire");
    writer.allow(receipt("crash-wire").size());
    peer.write(input);
    OperationsPeer::verifyReceipt(peer.read(), "crash-wire");
    wireRequire(events.wait(Point::before_core, "crash-wire"), "worker barrier was never reached");
    std::fputs("complete RECEIPT crash-wire\n", stderr);
    std::fflush(stderr);
    events.release("crash-wire");
    peer.expectEof();
    std::_Exit(74);
}

void verifyCrash(const std::string& path, CrashCase scenario, std::vector<std::string> expected) {
    ASSERT_EXIT(crashAtOperation(path, scenario), ::testing::ExitedWithCode(72), "complete RECEIPT crash-wire");
    if (!::testing::internal::InDeathTestChild()) {
        EXPECT_EQ(storedMessages(path, "crash-queue"), expected);
    }
}

void requireOperationsForCrashTest() {
    OperationsFixture probe;
    OperationsPeer peer(probe.port);
    peer.start();
}

// REQ-73-2
TEST(WireContractTest, CommitReplyLost) {
    try {
        requireOperationsForCrashTest();
        OperationsStorage scratch;
        const auto name = Poco::Environment::get("TINY_MQ_WIRE_CRASH_ROOT", scratch.path);
        TestEnvironment root("TINY_MQ_WIRE_CRASH_ROOT", name);
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        for (const bool after : {false, true}) {
            SCOPED_TRACE(after);
            verifyCrash(name + (after ? "-committed" : "-uncommitted"), {CrashOperation::commit, after, {}},
                        after ? std::vector<std::string>{"persistent"} : std::vector<std::string>{});
            if (!::testing::internal::InDeathTestChild()) {
                std::filesystem::remove_all(name + (after ? "-committed" : "-uncommitted"));
            }
        }
    } catch (const RequiredOperationsUnsupported& error) {
        ADD_FAILURE() << error.what();
    }
}

// REQ-73-2
TEST(WireContractTest, SendAndAckReplyLost) {
    try {
        requireOperationsForCrashTest();
        OperationsStorage scratch;
        const auto name = Poco::Environment::get("TINY_MQ_WIRE_CRASH_ROOT", scratch.path);
        TestEnvironment root("TINY_MQ_WIRE_CRASH_ROOT", name);
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        unsigned index = 0;
        const auto verify = [&](CrashCase scenario, std::vector<std::string> expected) {
            const auto path = name + "-" + std::to_string(index++);
            verifyCrash(path, scenario, std::move(expected));
            if (!::testing::internal::InDeathTestChild()) {
                std::filesystem::remove_all(path);
            }
        };
        for (const bool after : {false, true}) {
            SCOPED_TRACE(after);
            for (const auto mode : {std::optional<int>{}, std::optional<int>{2}, std::optional<int>{1}}) {
                SCOPED_TRACE(mode.value_or(0));
                verify({CrashOperation::send, after, mode}, after && mode.value_or(2) == 2 ?
                    std::vector<std::string>{"sent"} : std::vector<std::string>{});
            }
            for (const int mode : {1, 2}) {
                SCOPED_TRACE(mode);
                verify({CrashOperation::acknowledge, after, mode}, !after && mode == 2 ?
                    std::vector<std::string>{"acknowledged"} : std::vector<std::string>{});
            }
        }
        verify({CrashOperation::staged, true, 2}, {});
    } catch (const RequiredOperationsUnsupported& error) {
        ADD_FAILURE() << error.what();
    }
}

void WireQueueThroughput(benchmark::State& state) {
    constexpr std::size_t count = 10'000;
    try {
        OperationsFixture fixture;
        OperationsPeer producer(fixture.port);
        OperationsPeer consumer(fixture.port);
        producer.start();
        consumer.start();
        producer.call("CONNECTION_START");
        consumer.call("CONNECTION_START");
        const auto producerSession = producer.session();
        const auto consumerSession = consumer.session();
        const auto outgoing = producer.queue(producerSession, "wire-throughput");
        const auto incoming = consumer.queue(consumerSession, "wire-throughput");
        const auto subscription = consumer.consumer(consumerSession, incoming);
        std::vector<std::string> payloads;
        payloads.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            auto payload = std::to_string(index) + ":";
            payload.resize(256, 'x');
            payloads.push_back(std::move(payload));
        }
        for (auto iteration : state) {
            (void)iteration;
            std::mutex mutex;
            std::condition_variable changed;
            std::size_t sent = 0;
            std::size_t received = 0;
            bool cancelled = false;
            std::exception_ptr failure;
            const auto deadline = std::chrono::steady_clock::now() + 300s;
            auto receiveFinished = std::chrono::steady_clock::time_point{};
            // Each peer belongs to one thread. RECEIVE is nonblocking: only
            // ask for an item after a successful SEND has made it available.
            // The sender never waits for the receiver or its ACK.
            std::jthread reader([&] {
                try {
                    while (received < count) {
                        {
                            std::unique_lock lock(mutex);
                            wireRequire(changed.wait_until(lock, deadline, [&] {
                                return cancelled || sent > received;
                            }), "queue throughput receive deadline exceeded");
                            if (cancelled) {
                                return;
                            }
                        }
                        wireRequire(std::chrono::steady_clock::now() <= deadline,
                            "queue throughput receive deadline exceeded");
                        const auto id = consumer.send("RECEIVE", consumerSession,
                            {{1, stringTag(subscription)}});
                        OperationsPeer::verifyReceipt(consumer.read(), id);
                        auto response = consumer.read();
                        if (response.headers.contains("x-tinymq-result")) {
                            consumer.verifyMessage(response, id);
                            wireRequire(response.get("x-tinymq-result") == "ok" &&
                                response.get("x-tinymq-session") == consumerSession &&
                                response.body == tmq({{1, intTag(0)}}),
                                "queue throughput invalid empty RECEIVE response");
                            // A contended queue try-lock can return empty even
                            // after SEND succeeded. Retry within the same bound.
                            std::this_thread::yield();
                            continue;
                        }
                        consumer.verifyDelivery(response, id, consumerSession, subscription);
                        wireRequire(consumer.terminal(id).body == tmq({{1, intTag(1)}}),
                            "queue throughput RECEIVE count was not one");
                        wireRequire(receivedText(response.body) == payloads[received],
                            "queue throughput lost, duplicated or reordered a payload");
                        consumer.call("ACK_SESSION", consumerSession);
                        ++received;
                        wireRequire(std::chrono::steady_clock::now() <= deadline,
                            "queue throughput receive deadline exceeded");
                    }
                    receiveFinished = std::chrono::steady_clock::now();
                } catch (...) {
                    const std::lock_guard lock(mutex);
                    if (!failure) {
                        failure = std::current_exception();
                    }
                    cancelled = true;
                    changed.notify_all();
                }
            });
            const auto started = std::chrono::steady_clock::now();
            try {
                for (const auto& payload : payloads) {
                    {
                        const std::lock_guard lock(mutex);
                        wireRequire(!cancelled, "queue throughput receiver failed");
                    }
                    wireRequire(std::chrono::steady_clock::now() <= deadline,
                        "queue throughput send deadline exceeded");
                    producer.sendText(producerSession, outgoing, payload, static_cast<int>(state.range(0)));
                    {
                        const std::lock_guard lock(mutex);
                        ++sent;
                    }
                    changed.notify_one();
                }
            } catch (...) {
                const std::lock_guard lock(mutex);
                if (!failure) {
                    failure = std::current_exception();
                }
                cancelled = true;
                changed.notify_all();
            }
            const auto sendFinished = std::chrono::steady_clock::now();
            reader.join();
            if (failure) {
                std::rethrow_exception(failure);
            }
            wireRequire(sent == count && received == count, "queue throughput count mismatch");
            const auto elapsed = std::chrono::duration<double>(
                std::max(sendFinished, receiveFinished) - started).count();
            wireRequire(elapsed > 0, "queue throughput clock did not advance");
            // Exclude this probe from the timed interval; it still gates the
            // result so extra deliveries cannot produce a successful rate.
            consumer.empty(consumerSession, subscription);
            state.SetIterationTime(elapsed);
            state.SetItemsProcessed(static_cast<std::int64_t>(count));
            state.counters["sent"] = static_cast<double>(sent);
            state.counters["received"] = static_cast<double>(received);
            state.counters["elapsed_seconds"] = elapsed;
            state.counters["messages_per_second"] = static_cast<double>(count) / elapsed;
        }
    } catch (const std::exception& error) {
        state.SkipWithError(error.what());
    }
}

BENCHMARK(WireQueueThroughput)->Arg(1)->Arg(2)->Iterations(1)->UseManualTime();

void WireOperationsProfile(benchmark::State& state) {
    try {
        OperationsFixture fixture;
        OperationsPeer peer(fixture.port);
        peer.start();
        peer.call("CONNECTION_START");
        const auto sid = peer.session();
        const auto q = peer.queue(sid, "wire-benchmark");
        const auto sub = peer.consumer(sid, q);
        const std::string text(256, 'x');
        std::vector<double> durations;
        for (auto iteration : state) {
            (void)iteration;
            const auto start = std::chrono::steady_clock::now();
            peer.sendText(sid, q, text, static_cast<int>(state.range(0)));
            wireRequire(receivedText(peer.receive(sid, sub).body) == text, "benchmark lost payload");
            peer.call("ACK_SESSION", sid);
            durations.push_back(std::chrono::duration<double, std::micro>(
                std::chrono::steady_clock::now() - start).count());
        }
        std::sort(durations.begin(), durations.end());
        const auto rss = peakRssBytes();
        if (durations.empty() || !rss.has_value()) {
            state.SkipWithError("cannot measure operations profile");
            return;
        }
        state.SetItemsProcessed(static_cast<std::int64_t>(durations.size()));
        state.counters["p95_round_trip_us"] = durations[(durations.size() - 1) * 95 / 100];
        state.counters["p99_round_trip_us"] = durations[(durations.size() - 1) * 99 / 100];
        state.counters["peak_rss_bytes"] = *rss;
        state.counters["errors"] = 0;
    } catch (const std::exception& error) {
        state.SkipWithError(error.what());
    }
}

BENCHMARK(WireOperationsProfile)->Arg(1)->Arg(2)->MeasureProcessCPUTime()->UseRealTime();

}  // namespace

namespace {
// Public, language-independent bytes exercise the existing loopback peer.
// REQ-73-2
TEST(WireContractTest, SdkPublishedVectors) {
    try {
        const auto path = std::filesystem::path(__FILE__).parent_path() /
            "fixtures" / "stomp-operations-v1.tsv";
        auto* input = std::fopen(path.string().c_str(), "rb");
        ASSERT_NE(input, nullptr) << path;
        std::string contents;
        for (int c; (c = std::fgetc(input)) != EOF;) {
            contents.push_back(static_cast<char>(c));
            if (contents.size() > 65536) {
                break;
            }
        }
        const bool readError = std::ferror(input) != 0;
        std::fclose(input);
        ASSERT_FALSE(readError);
        ASSERT_LE(contents.size(), 65536u);
        ASSERT_FALSE(contents.empty());
        ASSERT_EQ(contents.back(), '\n') << "truncated vector file";
        const auto decode = [](std::string_view encoded) {
            wireRequire(!encoded.empty() && encoded.size() % 2 == 0, "invalid hex length");
            std::string bytes;
            for (std::size_t i = 0; i < encoded.size(); i += 2) {
                unsigned value = 0;
                const auto end = encoded.data() + i + 2;
                const auto parsed = std::from_chars(encoded.data() + i, end, value, 16);
                wireRequire(parsed.ec == std::errc{} && parsed.ptr == end, "invalid hex octet");
                bytes.push_back(static_cast<char>(value));
            }
            return bytes;
        };
        std::vector<std::array<std::string, 7>> rows;
        std::size_t start = 0;
        while (start < contents.size()) {
            const auto end = contents.find('\n', start);
            const auto line = std::string_view(contents).substr(start, end - start);
            start = end + 1;
            if (line.starts_with('#')) {
                continue;
            }
            wireRequire(!line.empty(), "empty vector record");
            std::array<std::string, 7> fields;
            std::size_t first = 0;
            for (std::size_t column = 0; column < fields.size(); ++column) {
                const auto tab = line.find('\t', first);
                wireRequire((column == 6) == (tab == std::string_view::npos), "vector column count");
                fields[column] = line.substr(first, tab == std::string_view::npos ? tab : tab - first);
                wireRequire(!fields[column].empty(), "empty vector field");
                first = tab == std::string_view::npos ? line.size() : tab + 1;
            }
            rows.push_back(std::move(fields));
        }
        const std::array<std::string_view, 13> ids{
            "plain", "framing", "operations", "dependency", "missing-dependency", "unknown-capability",
            "plain-send", "plain-subscribe", "start", "unsupported", "session", "truncated", "stop"};
        ASSERT_EQ(rows.size(), ids.size()) << "missing or extra vectors";
        OperationsFixture fixture;
        OperationsPeer commandsPeer(fixture.port);
        commandsPeer.start();
        for (std::size_t index = 0; index < rows.size(); ++index) {
            const auto& row = rows[index];
            SCOPED_TRACE(row[0]);
            ASSERT_EQ(row[0], ids[index]) << "unknown, reordered or duplicate vector";
            const auto request = decode(row[2]);
            ASSERT_FALSE(request.empty());
            ASSERT_EQ(request.back(), '\0');
            if (index < 8) {
                ASSERT_EQ(row[1], index < 6 ? "negotiate" : "plain");
                ASSERT_EQ(row[5], "-");
                OperationsPeer peer(fixture.port);
                if (index >= 6) {
                    ASSERT_EQ(peer.connect({}, {}).command, "CONNECTED");
                }
                peer.write(std::string_view(request).substr(0, request.size() / 2));
                peer.write(std::string_view(request).substr(request.size() / 2));
                const auto observed = peer.read();
                EXPECT_EQ(observed.command, row[3]);
                EXPECT_EQ(observed.get("message"), row[4] == "-" ? "" : row[4]);
                EXPECT_EQ(observed.get("x-tinymq-capabilities"), row[6] == "-" ? "" : row[6]);
                if (row[4] == "-") {
                    EXPECT_FALSE(observed.headers.contains("message"));
                }
                if (row[6] == "-") {
                    EXPECT_FALSE(observed.headers.contains("x-tinymq-capabilities"));
                }
                EXPECT_TRUE(observed.body.empty());
                if (observed.command == "CONNECTED") {
                    EXPECT_EQ(observed.get("version"), "1.2");
                    EXPECT_EQ(observed.get("heart-beat"), "0,0");
                } else {
                    peer.expectEof();
                }
                continue;
            }
            ASSERT_EQ(row[1], index == 8 ? "glued" : "operation");
            ASSERT_EQ(row[3], "MESSAGE");
            ASSERT_EQ(row[6], "-");
            ASSERT_EQ(row[4], index == 9 || index == 11 ? "invalid-argument" : "ok");
            ASSERT_EQ(decode(row[5]), std::string("TMQ1\0\0", 6));
            // Fragment the first command and coalesce a legal heartbeat after its NUL.
            if (index == 8) {
                commandsPeer.write(std::string_view(request).substr(0, 1));
                commandsPeer.write(request.substr(1) + "\n");
            } else {
                commandsPeer.write(std::string_view(request).substr(0, request.size() / 2));
                commandsPeer.write(std::string_view(request).substr(request.size() / 2));
            }
            const auto transport = commandsPeer.read();
            OperationsPeer::verifyReceipt(transport, row[0]);
            EXPECT_TRUE(transport.get("x-tinymq-result").empty());
            EXPECT_TRUE(transport.get("x-tinymq-ack").empty());
            EXPECT_FALSE(transport.headers.contains("x-tinymq-result"));
            EXPECT_FALSE(transport.headers.contains("x-tinymq-ack"));
            const auto terminal = commandsPeer.terminal(row[0], row[4]);
            EXPECT_EQ(terminal.body, decode(row[5]));
            EXPECT_TRUE(terminal.get("x-tinymq-ack").empty());
            EXPECT_FALSE(terminal.headers.contains("x-tinymq-ack"));
            if (index == 10) {
                EXPECT_FALSE(terminal.get("x-tinymq-session").empty());
            } else {
                EXPECT_TRUE(terminal.get("x-tinymq-session").empty());
                EXPECT_FALSE(terminal.headers.contains("x-tinymq-session"));
            }
        }
    } catch (const std::exception& error) {
        ADD_FAILURE() << error.what();
    }
}
}  // namespace
