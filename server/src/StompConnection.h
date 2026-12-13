#ifndef TINY_MQ_STOMP_CONNECTION_H
#define TINY_MQ_STOMP_CONNECTION_H

#include "WireConnection.h"

#include <memory>
#include <functional>
#include "BrokerServer.h"

namespace tiny_mq {

class Exchange;

#ifdef ENABLE_TESTS
namespace internal {
std::optional<std::uint64_t> nextOperationsId(std::uint64_t& next) noexcept;
}  // namespace internal
#endif

class StompConnection final : public WireConnection {
 public:
  StompConnection(WireLimits limits, WireTime accepted);
  ~StompConnection() noexcept override;
  WireResult handle(const WireInput& input) override;

 private:
  friend class BrokerServer;
  void bindExchange(Exchange& exchange) noexcept;
  void retireTransport() noexcept;
  void bindRuntime(std::uint64_t generation,
      std::function<bool(std::function<void()>, std::function<void()>)> submit,
      const BrokerDependencies& dependencies,
      std::function<void(std::function<void()>)> cleanup);

  struct Impl;
  std::shared_ptr<Impl> impl_;
};

}  // namespace tiny_mq

#endif
