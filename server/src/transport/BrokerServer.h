#ifndef TINY_MQ_BROKER_SERVER_H
#define TINY_MQ_BROKER_SERVER_H

#include "WireConnection.h"

#include <Poco/Net/StreamSocket.h>
#include <functional>
#include <memory>
#include <optional>
#include <cstdint>
#include <string>
#include <string_view>

namespace tiny_mq {

class Exchange;

enum class BrokerHealth { not_started, running, stopping, stopped };
struct OperatorQueueSnapshot {
  BrokerHealth health;
  std::optional<std::uint64_t> readyBacklog;
};

using WireFactory = std::function<std::unique_ptr<WireConnection>(const WireLimits&, WireTime)>;
using WireClock = std::function<WireTime()>;
enum class WireWriteStatus { progress, would_block, failed };
struct WireWriteResult {
  WireWriteStatus status;
  std::size_t bytes;
};
using WireWriter = std::function<WireWriteResult(Poco::Net::StreamSocket&, std::span<const std::byte>)>;

#ifdef ENABLE_TESTS
namespace internal {
enum class WireOperationTestPoint {
  before_core,
  disconnect_cutoff,
  completion_retired
};
struct WireOperationTestEvent {
  WireOperationTestPoint point;
  std::uint64_t generation;
  std::string_view receipt_id;
  bool result_ok = false;
};
using WireOperationObserver = std::function<void(WireOperationTestEvent)>;
using WireBusyBudgetClamp = std::function<std::size_t(
    std::uint64_t generation, std::string_view receipt_id,
    std::size_t available_bytes, std::size_t refusal_pair_bytes)>;
}  // namespace internal
#endif

struct BrokerDependencies {
  WireFactory factory;
  WireClock clock;
  WireWriter writer;
  std::shared_ptr<Exchange> exchange = {};
#ifdef ENABLE_TESTS
  internal::WireOperationObserver observe_operations = {};
  internal::WireBusyBudgetClamp clamp_busy_budget = {};
#endif
};

class BrokerServer final {
 public:
  explicit BrokerServer(WireLimits limits = {});
  BrokerServer(WireLimits limits, BrokerDependencies dependencies);
  static BrokerDependencies productionDependencies();
  ~BrokerServer() noexcept;
  std::uint16_t startLoopback();
  void notifyClockChanged();
  void stop() noexcept;
  OperatorQueueSnapshot operatorSnapshot(const std::string& queueName) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace tiny_mq

#endif
