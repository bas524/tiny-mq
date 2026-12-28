// REQ-82-1 — protected local operator contract. No product fallback or skip.
#include "BrokerServer.h"
#include "Connection.h"
#include "DeliveryClock.h"
#include "Exchange.h"
#include "Producer.h"
#include "Session.h"
#include "TextMessage.h"
#include <gtest/gtest.h>
#include <Poco/Exception.h>
#include <Poco/Net/SocketAddress.h>
#include <Poco/TemporaryFile.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <type_traits>

namespace tiny_mq::internal {
void observeCommitPreparation(const std::function<void()>* observer);
}
namespace {
using namespace tiny_mq;
using namespace std::chrono_literals;
constexpr int64_t epoch = 50'000;

struct Storage {
  std::string path = Poco::TemporaryFile::tempName();
  Storage() { DeliveryClock::setTestTime(epoch); }
  ~Storage() {
    DeliveryClock::setTestTime(-1);
    std::error_code error;
    std::filesystem::remove_all(path, error);
  }
};

template<class S, class F> void scenario(F function) {
  if constexpr (requires(const S& server, const std::string& name) { server.operatorSnapshot(name); }) {
    function.template operator()<S>();
  } else {
    ADD_FAILURE() << "operator snapshot API отсутствует (REQ-82-1)";
  }
}

template<class S> auto backlog(const S& server, const std::string& name) {
  return server.operatorSnapshot(name).readyBacklog;
}

template<class Predicate> bool until(Predicate predicate) {
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  do {
    if (predicate()) { return true; }
    std::this_thread::yield();
  } while (std::chrono::steady_clock::now() < deadline);
  return false;
}

template<class = void> BrokerDependencies dependencies(const std::shared_ptr<Exchange>& exchange) {
  auto result = BrokerServer::productionDependencies();
  result.exchange = exchange;
  return result;
}

template<class = void> std::string text(const Message::Ptr& message) {
  const auto value = Message::As<TextMessage>(message);
  return value ? value->text() : "<missing text>";
}

struct HandlerGate {
  std::mutex mutex;
  std::condition_variable changed;
  bool entered = false;
  bool released = false;
  void release() {
    const std::lock_guard lock(mutex);
    released = true;
    changed.notify_all();
  }
};
class HeldConnection final : public WireConnection {
 public:
  explicit HeldConnection(HandlerGate& gate) : gate_(gate) {}
  WireResult handle(const WireInput& input) override {
    if (std::holds_alternative<WireBytes>(input.event)) {
      std::unique_lock lock(gate_.mutex);
      gate_.entered = true;
      gate_.changed.notify_all();
      gate_.changed.wait(lock, [&] { return gate_.released; });
    }
    return {};
  }
 private:
  HandlerGate& gate_;
};
struct CommitObservation {
  explicit CommitObservation(const std::function<void()>& observer) { internal::observeCommitPreparation(&observer); }
  ~CommitObservation() { internal::observeCommitPreparation(nullptr); }
};
struct StopJoin {
  HandlerGate& gate;
  std::thread thread;
  ~StopJoin() { gate.release(); if (thread.joinable()) { thread.join(); } }
};

// REQ-82-1
TEST(OperatorSnapshotTest, Lifecycle) {
  scenario<BrokerServer>([]<class S>() {
    Storage storage;
    auto exchange = std::make_shared<Exchange>(Poco::Path(storage.path));
    S server({}, dependencies(exchange));
    using Health = decltype(server.operatorSnapshot("health").health);
    EXPECT_EQ(server.operatorSnapshot("health").health, Health::not_started);
    const auto port = server.startLoopback();
    EXPECT_EQ(server.operatorSnapshot("health").health, Health::running);
    // Independent ordinary framing smoke; operator introspection adds no wire command.
    Poco::Net::StreamSocket peer(Poco::Net::SocketAddress("127.0.0.1", port));
    peer.setReceiveTimeout(Poco::Timespan(3, 0));
    // Construct length from the literal, including the protocol NUL only.
    constexpr char wire[] = "CONNECT\naccept-version:1.2\nhost:localhost\nheart-beat:0,0\n\n\0";
    ASSERT_EQ(peer.sendBytes(wire, sizeof(wire) - 1), static_cast<int>(sizeof(wire) - 1));
    std::string response;
    char value = 0;
    while (peer.receiveBytes(&value, 1) == 1) {
      response.push_back(value);
      if (value == '\0') { break; }
    }
    EXPECT_TRUE(response.starts_with("CONNECTED\n"));
    EXPECT_EQ(server.operatorSnapshot("health").health, Health::running);
    server.stop();
    EXPECT_EQ(server.operatorSnapshot("health").health, Health::stopped);
    EXPECT_THROW(server.startLoopback(), Poco::IllegalStateException);
    EXPECT_EQ(server.operatorSnapshot("health").health, Health::stopped);
    server.stop();
    EXPECT_EQ(server.operatorSnapshot("health").health, Health::stopped);
    S neverStarted({}, dependencies(exchange));
    neverStarted.stop();
    EXPECT_EQ(neverStarted.operatorSnapshot("health").health, Health::stopped);

    HandlerGate gate;
    auto deps = dependencies(exchange);
    deps.factory = [&](const WireLimits&, WireTime) { return std::make_unique<HeldConnection>(gate); };
    S held({}, deps);
    Poco::Net::StreamSocket active(Poco::Net::SocketAddress("127.0.0.1", held.startLoopback()));
    ASSERT_EQ(active.sendBytes("x", 1), 1);
    bool entered;
    {
      std::unique_lock lock(gate.mutex);
      entered = gate.changed.wait_for(lock, 3s, [&] { return gate.entered; });
    }
    if (!entered) { gate.release(); }
    ASSERT_TRUE(entered);
    StopJoin joining{gate, std::thread([&] { held.stop(); })};
    EXPECT_TRUE(until([&] { return held.operatorSnapshot("health").health == Health::stopping; }));
    gate.release();
    joining.thread.join();
    EXPECT_EQ(held.operatorSnapshot("health").health, Health::stopped);
    std::atomic_bool failClock{false};
    auto broken = dependencies(exchange);
    broken.clock = [&] {
      if (failClock.load()) { throw Poco::IOException("controlled reactor clock failure"); }
      return std::chrono::steady_clock::now();
    };
    S crashed({}, broken);
    crashed.startLoopback();
    EXPECT_EQ(crashed.operatorSnapshot("health").health, Health::running);
    failClock.store(true);
    crashed.notifyClockChanged();
    EXPECT_TRUE(until([&] { return crashed.operatorSnapshot("health").health == Health::stopped; }));
    crashed.stop();
    EXPECT_EQ(crashed.operatorSnapshot("health").health, Health::stopped);

  });
}

// REQ-82-1
TEST(OperatorSnapshotTest, ReadyBacklog) {
  scenario<BrokerServer>([]<class S>() {
    for (auto mode : {Message::PERSISTENT, Message::NOT_PERSISTENT}) {
      SCOPED_TRACE(mode);
      Storage storage;
      auto exchange = std::make_shared<Exchange>(Poco::Path(storage.path));
      S server({}, dependencies(exchange));
      Connection connection(*exchange);
      auto& session = connection.createSession(Session::INDIVIDUAL_ACKNOWLEDGE);
      auto queue = session.createDestination(destination::Queue, "ready");
      auto producer = session.createProducer(queue);
      auto consumer = session.createConsumer(queue);
      connection.start();
      for (const auto* body : {"first", "second", "third"}) {
        producer->send(session.createTextMessage(body, mode));
      }
      for (int i = 0; i < 5; ++i) { EXPECT_EQ(backlog(server, "ready"), 3u); }
      auto& automatic = connection.createSession(Session::AUTO_ACKNOWLEDGE);
      auto reservationConsumer = automatic.createConsumer(queue);
      HandlerGate reservation;
      ReceiveBodyResult checked;
      StopJoin checking{reservation, std::thread([&] {
        checked = reservationConsumer->receiveChecked([&](const Message&) {
          std::unique_lock lock(reservation.mutex);
          reservation.entered = true;
          reservation.changed.notify_all();
          reservation.changed.wait(lock, [&] { return reservation.released; });
          return false;
        }, 0);
      })};
      bool reserved;
      {
        std::unique_lock lock(reservation.mutex);
        reserved = reservation.changed.wait_for(lock, 3s, [&] { return reservation.entered; });
      }
      EXPECT_TRUE(reserved);
      if (reserved) { EXPECT_EQ(backlog(server, "ready"), 3u); }
      reservation.release();
      checking.thread.join();
      EXPECT_EQ(checked.disposition, ReceiveBodyDisposition::incompatible);
      EXPECT_EQ(backlog(server, "ready"), 3u);
      auto first = consumer->receiveNoWait();
      ASSERT_TRUE(first);
      EXPECT_EQ(text(first), "first");
      EXPECT_EQ(first->jmsHeaders.jmsDeliveryCount(), 1);
      EXPECT_EQ(backlog(server, "ready"), 2u);
      consumer->acknowledgeOn(*first);
      EXPECT_EQ(backlog(server, "ready"), 2u);
      auto second = consumer->receiveNoWait();
      ASSERT_TRUE(second);
      EXPECT_EQ(text(second), "second");
      EXPECT_EQ(backlog(server, "ready"), 1u);
      session.recover();
      EXPECT_EQ(backlog(server, "ready"), 2u);
      std::set<std::string> remaining;
      for (int i = 0; i < 2; ++i) {
        auto value = consumer->receiveNoWait();
        ASSERT_TRUE(value);
        const auto body = text(value);
        EXPECT_TRUE(remaining.insert(body).second);
        EXPECT_EQ(value->jmsHeaders.jmsDeliveryCount(), body == "second" ? 2 : 1);
        consumer->acknowledgeOn(*value);
      }
      EXPECT_EQ(remaining, (std::set<std::string>{"second", "third"}));
      EXPECT_EQ(backlog(server, "ready"), 0u);
      EXPECT_FALSE(consumer->receiveNoWait());
    }
  });
}

// REQ-82-1
TEST(OperatorSnapshotTest, TransactionAndDelay) {
  scenario<BrokerServer>([]<class S>() {
    for (auto mode : {Message::PERSISTENT, Message::NOT_PERSISTENT}) {
      SCOPED_TRACE(mode);
      Storage storage;
      auto exchange = std::make_shared<Exchange>(Poco::Path(storage.path));
      S server({}, dependencies(exchange));
      Connection connection(*exchange);
      auto& tx = connection.createSession(Session::SESSION_TRANSACTED);
      auto& session = connection.createSession(Session::INDIVIDUAL_ACKNOWLEDGE);
      auto queue = tx.createDestination(destination::Queue, "transaction");
      auto producer = tx.createProducer(queue);
      auto consumer = session.createConsumer(queue);
      connection.start();
      producer->send(tx.createTextMessage("committed", mode));
      producer->send(tx.createTextMessage("committed too", mode));
      EXPECT_EQ(backlog(server, "transaction"), 0u);
      if (mode == Message::PERSISTENT) {
        HandlerGate prepared;
        std::exception_ptr commitFailure;
        const std::function<void()> hold = [&] {
          std::unique_lock lock(prepared.mutex);
          prepared.entered = true;
          prepared.changed.notify_all();
          prepared.changed.wait(lock, [&] { return prepared.released; });
        };
        // This seam precedes insertion; physical pre-publication bands are
        // covered by the separate required source-review criterion.
        CommitObservation observation(hold);
        StopJoin commit{prepared, std::thread([&] {
          try { tx.commit(); } catch (...) { commitFailure = std::current_exception(); }
        })};
        bool reached;
        {
          std::unique_lock lock(prepared.mutex);
          reached = prepared.changed.wait_for(lock, 3s, [&] { return prepared.entered; });
        }
        EXPECT_TRUE(reached);
        // The observer runs under the registry lock; snapshot must wait for commit.
        // Pre-publication physical bands remain a source-review criterion.
        prepared.release();
        commit.thread.join();
        if (commitFailure) { std::rethrow_exception(commitFailure); }
      } else {
        tx.commit();
      }
      EXPECT_EQ(backlog(server, "transaction"), 2u);
      producer->send(tx.createTextMessage("rolled back", mode));
      EXPECT_EQ(backlog(server, "transaction"), 2u);
      tx.rollback();
      EXPECT_EQ(backlog(server, "transaction"), 2u);
      for (int i = 0; i < 2; ++i) {
        auto value = consumer->receiveNoWait(); ASSERT_TRUE(value); consumer->acknowledgeOn(*value);
      }
      auto normal = session.createProducer(queue);
      normal->send(session.createTextMessage("delayed", mode), SendOptions{mode, 4, 0, 50});
      EXPECT_EQ(backlog(server, "transaction"), 0u);
      DeliveryClock::setTestTime(epoch + 49);
      EXPECT_EQ(backlog(server, "transaction"), 0u);
      DeliveryClock::setTestTime(epoch + 50);
      auto browser = session.createQueueBrowser(queue);
      ASSERT_TRUE(until([&] { return browser.enumerate().size() == 1; }));
      EXPECT_EQ(backlog(server, "transaction"), 1u);
      auto delayed = consumer->receiveNoWait(); ASSERT_TRUE(delayed);
      EXPECT_EQ(text(delayed), "delayed"); consumer->acknowledgeOn(*delayed);
      queue->setRedeliveryPolicy({-1, 50, 50, {}});
      normal->send(session.createTextMessage("retry", mode));
      auto retry = consumer->receiveNoWait(); ASSERT_TRUE(retry);
      session.recover();
      EXPECT_EQ(backlog(server, "transaction"), 0u);
      DeliveryClock::setTestTime(epoch + 99);
      EXPECT_EQ(backlog(server, "transaction"), 0u);
      DeliveryClock::setTestTime(epoch + 100);
      ASSERT_TRUE(until([&] { return browser.enumerate().size() == 1; }));
      EXPECT_EQ(backlog(server, "transaction"), 1u);
      auto restored = consumer->receiveNoWait(); ASSERT_TRUE(restored);
      EXPECT_EQ(text(restored), "retry");
      EXPECT_EQ(restored->jmsHeaders.jmsDeliveryCount(), 2);
      consumer->acknowledgeOn(*restored);
      EXPECT_EQ(backlog(server, "transaction"), 0u);
    }
  });
}

// REQ-82-1
TEST(OperatorSnapshotTest, MissingAndArguments) {
  scenario<BrokerServer>([]<class S>() {
    Storage storage;
    auto exchange = std::make_shared<Exchange>(Poco::Path(storage.path));
    S server({}, dependencies(exchange));
    EXPECT_FALSE(backlog(server, "missing").has_value());
    EXPECT_FALSE(backlog(server, "missing").has_value());
    EXPECT_THROW(server.operatorSnapshot(""), Poco::InvalidArgumentException);
    Connection connection(*exchange);
    auto& session = connection.createSession();
    session.createDestination(destination::Queue, "empty");
    EXPECT_EQ(backlog(server, "empty"), 0u);
    // Exact-name policy from the accepted initial Owner decision.
    session.createDestination(destination::Topic, "topic-only");
    EXPECT_FALSE(backlog(server, "topic-only").has_value());
    auto temporary = session.createTemporaryQueue();
    EXPECT_FALSE(backlog(server, temporary->name()).has_value());
    session.createDestination(destination::Topic, "empty");
    EXPECT_EQ(backlog(server, "empty"), 0u);
    for (const auto& name : {std::string("queue with-space"), std::string("%2Fqueue")}) {
      auto named = session.createDestination(destination::Queue, name);
      session.createProducer(named)->send(session.createTextMessage("exact-name"));
      EXPECT_EQ(backlog(server, name), 1u);
    }
    EXPECT_FALSE(backlog(server, "/queue").has_value());
    EXPECT_FALSE(backlog(server, "missing").has_value());
    S injected({}, BrokerServer::productionDependencies());
    EXPECT_THROW(injected.operatorSnapshot("empty"), Poco::IllegalStateException);
    EXPECT_THROW(injected.operatorSnapshot(""), Poco::InvalidArgumentException);
  });
}

// REQ-82-1
TEST(OperatorSnapshotTest, ConcurrentSnapshot) {
  scenario<BrokerServer>([]<class S>() {
    for (auto mode : {Message::PERSISTENT, Message::NOT_PERSISTENT}) {
      SCOPED_TRACE(mode);
      Storage storage;
      auto exchange = std::make_shared<Exchange>(Poco::Path(storage.path));
      S server({}, dependencies(exchange));
      Connection sending(*exchange), receiving(*exchange);
      auto& sender = sending.createSession(Session::SESSION_TRANSACTED);
      auto& receiver = receiving.createSession(Session::INDIVIDUAL_ACKNOWLEDGE);
      auto queue = sender.createDestination(destination::Queue, "concurrent");
      auto producer = sender.createProducer(queue);
      auto consumer = receiver.createConsumer(queue);
      receiving.start();
      std::atomic_bool done{false}, cancel{false};
      std::atomic_size_t published{0}, acknowledged{0}, samples{0};
      std::mutex failureMutex;
      std::exception_ptr failure;
      const auto saveFailure = [&] {
        const std::lock_guard lock(failureMutex);
        if (!failure) { failure = std::current_exception(); }
      };
      std::jthread writer([&] {
        try {
          for (int i = 0; i < 80; ++i) {
            producer->send(sender.createTextMessage(std::to_string(i), mode));
            if ((i + 1) % 4 == 0) { sender.commit(); published += 4; }
          }
        } catch (...) { saveFailure(); }
        done.store(true);
      });
      std::set<std::string> delivered;
      std::optional<std::string> recovered;
      std::jthread reader([&] {
        try {
          while (!cancel.load() && acknowledged.load() < 50) {
            auto value = consumer->receive(10);
            if (!value) {
              if (done.load() && published.load() < 50) { break; }
              continue;
            }
            if (!recovered) {
              recovered = text(value);
              EXPECT_EQ(value->jmsHeaders.jmsDeliveryCount(), 1);
              receiver.recover();
              continue;
            }
            EXPECT_EQ(value->jmsHeaders.jmsDeliveryCount(), text(value) == *recovered ? 2 : 1);
            EXPECT_TRUE(delivered.insert(text(value)).second);
            consumer->acknowledgeOn(*value);
            ++acknowledged;
          }
        } catch (...) { saveFailure(); }
      });
      const auto deadline = std::chrono::steady_clock::now() + 5s;
      do {
        auto count = backlog(server, "concurrent");
        EXPECT_TRUE(count.has_value());
        if (count) { EXPECT_LE(*count, 80u); }
        ++samples;
        std::this_thread::yield();
      } while ((!done.load() || acknowledged.load() < 50) && std::chrono::steady_clock::now() < deadline);
      cancel.store(true);
      writer.join(); reader.join();
      if (failure) { std::rethrow_exception(failure); }
      EXPECT_GT(samples.load(), 0u);
      EXPECT_EQ(published.load(), 80u);
      EXPECT_EQ(acknowledged.load(), 50u);
      EXPECT_EQ(backlog(server, "concurrent"), 30u);
      for (int i = 0; i < 30; ++i) {
        auto value = consumer->receiveNoWait(); ASSERT_TRUE(value);
        EXPECT_TRUE(delivered.insert(text(value)).second);
        ASSERT_TRUE(recovered);
        EXPECT_EQ(value->jmsHeaders.jmsDeliveryCount(), text(value) == *recovered ? 2 : 1);
        consumer->acknowledgeOn(*value);
      }
      std::set<std::string> expected;
      for (int i = 0; i < 80; ++i) { expected.insert(std::to_string(i)); }
      EXPECT_EQ(delivered, expected);
      EXPECT_EQ(backlog(server, "concurrent"), 0u);
      EXPECT_FALSE(consumer->receiveNoWait());
    }
  });
}

// REQ-82-1
TEST(OperatorSnapshotTest, OccupancyAndPrivacy) {
  scenario<BrokerServer>([]<class S>() {
    for (auto mode : {Message::PERSISTENT, Message::NOT_PERSISTENT}) {
      Storage storage;
      auto exchange = std::make_shared<Exchange>(Poco::Path(storage.path));
      S server({}, dependencies(exchange));
      using Snapshot = decltype(server.operatorSnapshot("occupancy"));
      static_assert(std::is_same_v<decltype(std::declval<Snapshot>().readyBacklog), std::optional<std::uint64_t>>);
      static_assert(!requires(Snapshot snapshot) { snapshot.body; });
      static_assert(!requires(Snapshot snapshot) { snapshot.headers; });
      static_assert(!requires(Snapshot snapshot) { snapshot.messageId; });
      static_assert(!requires(Snapshot snapshot) { snapshot.identity; });
      Connection connection(*exchange);
      auto& session = connection.createSession(Session::INDIVIDUAL_ACKNOWLEDGE);
      auto queue = session.createDestination(destination::Queue, "occupancy");
      auto producer = session.createProducer(queue);
      auto consumer = session.createConsumer(queue);
      connection.start();
      producer->send(session.createTextMessage("expired secret", mode), SendOptions{mode, 4, 10, 0});
      producer->send(session.createTextMessage("first visible", mode));
      producer->send(session.createTextMessage("second visible", mode));
      DeliveryClock::setTestTime(epoch + 9);
      EXPECT_EQ(backlog(server, "occupancy"), 3u);
      DeliveryClock::setTestTime(epoch + 10);
      for (int i = 0; i < 4; ++i) {
        const auto snapshot = server.operatorSnapshot("occupancy");
        const auto [health, count] = snapshot;
        static_cast<void>(health);
        EXPECT_EQ(count, 3u);
      }
      auto first = consumer->receiveNoWait(); ASSERT_TRUE(first);
      EXPECT_EQ(text(first), "first visible");
      EXPECT_EQ(first->jmsHeaders.jmsDeliveryCount(), 1);
      EXPECT_EQ(backlog(server, "occupancy"), 1u);
      consumer->acknowledgeOn(*first);
      auto second = consumer->receiveNoWait(); ASSERT_TRUE(second);
      EXPECT_EQ(text(second), "second visible");
      EXPECT_EQ(second->jmsHeaders.jmsDeliveryCount(), 1);
      consumer->acknowledgeOn(*second);
      EXPECT_FALSE(consumer->receiveNoWait());
      EXPECT_EQ(backlog(server, "occupancy"), 0u);
      // Cover all ten physical bands, including both priority extremes.
      for (int priority = 0; priority < 10; ++priority) {
        producer->send(session.createTextMessage(std::to_string(priority), mode),
                       SendOptions{mode, priority, 0, 0});
      }
      DeliveryClock::setTestTime(epoch + 1'000);
      EXPECT_EQ(backlog(server, "occupancy"), 10u);
      for (int priority = 9; priority >= 0; --priority) {
        auto value = consumer->receiveNoWait(); ASSERT_TRUE(value);
        EXPECT_EQ(text(value), std::to_string(priority));
        EXPECT_EQ(backlog(server, "occupancy"), static_cast<unsigned>(priority));
        consumer->acknowledgeOn(*value);
      }
      EXPECT_FALSE(consumer->receiveNoWait());
    }
  });
}
}  // namespace
