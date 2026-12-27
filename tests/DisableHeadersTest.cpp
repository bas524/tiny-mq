//
// Disable MessageID / Timestamp tests for tiny-mq (JMS spec 14)
//

#include "DisableHeadersTest.h"
#include "Exchange.h"
#include "Session.h"
#include "Connection.h"
#include "TestHelper.h"

using tiny_mq::Connection;
using tiny_mq::Consumer;
using tiny_mq::Destination;
using tiny_mq::Message;
using tiny_mq::Producer;
using tiny_mq::Session;
using tiny_mq::TextMessage;

void DisableHeadersTest::SetUp() {
  RemoveTestStorageDir(CurrentTestSuiteStorageDir());
  _exchange = std::make_unique<tiny_mq::Exchange>(CurrentTestSuiteStorageDir());
}
void DisableHeadersTest::TearDown() {
  _exchange.reset();
  RemoveTestStorageDir(CurrentTestSuiteStorageDir());
}

// By default the provider assigns a "ID:" messageId and a non-zero timestamp.
TEST_F(DisableHeadersTest, testEnabledByDefault) {
  Connection connection(*_exchange);
  connection.start();
  Session &session = connection.createSession(Session::AcknowledgeMode::AUTO_ACKNOWLEDGE);
  Destination::Ptr queue = session.createDestination(tiny_mq::destination::Queue, CurrentTestName);
  Producer::Ptr producer = session.createProducer(queue);
  Consumer::Ptr consumer = session.createConsumer(queue);

  TextMessage msg = session.createTextMessage("hi");
  producer->send(msg);

  TextMessage::Ptr in = Message::As<TextMessage>(consumer->recv());
  ASSERT_NE(in, nullptr);
  EXPECT_FALSE(in->jmsHeaders.messageId.empty());
  EXPECT_EQ(0u, in->jmsHeaders.messageId.rfind("ID:", 0));  // starts with "ID:"
  EXPECT_GT(in->jmsHeaders.timestamp, 0);
}

// setDisableMessageID -> outgoing messageId stays empty.
TEST_F(DisableHeadersTest, testDisableMessageID) {
  Connection connection(*_exchange);
  connection.start();
  Session &session = connection.createSession(Session::AcknowledgeMode::AUTO_ACKNOWLEDGE);
  Destination::Ptr queue = session.createDestination(tiny_mq::destination::Queue, CurrentTestName);
  Producer::Ptr producer = session.createProducer(queue);
  Consumer::Ptr consumer = session.createConsumer(queue);

  producer->setDisableMessageID(true);
  EXPECT_TRUE(producer->isDisableMessageID());

  TextMessage msg = session.createTextMessage("hi");
  producer->send(msg);

  TextMessage::Ptr in = Message::As<TextMessage>(consumer->recv());
  ASSERT_NE(in, nullptr);
  EXPECT_TRUE(in->jmsHeaders.messageId.empty());
  EXPECT_GT(in->jmsHeaders.timestamp, 0);  // timestamp still set
}

// setDisableMessageTimestamp -> outgoing timestamp stays 0.
TEST_F(DisableHeadersTest, testDisableTimestamp) {
  Connection connection(*_exchange);
  connection.start();
  Session &session = connection.createSession(Session::AcknowledgeMode::AUTO_ACKNOWLEDGE);
  Destination::Ptr queue = session.createDestination(tiny_mq::destination::Queue, CurrentTestName);
  Producer::Ptr producer = session.createProducer(queue);
  Consumer::Ptr consumer = session.createConsumer(queue);

  producer->setDisableMessageTimestamp(true);
  EXPECT_TRUE(producer->isDisableMessageTimestamp());

  TextMessage msg = session.createTextMessage("hi");
  producer->send(msg);

  TextMessage::Ptr in = Message::As<TextMessage>(consumer->recv());
  ASSERT_NE(in, nullptr);
  EXPECT_EQ(0, in->jmsHeaders.timestamp);
  EXPECT_FALSE(in->jmsHeaders.messageId.empty());  // messageId still set
}

// REQ-93-1
TEST_F(DisableHeadersTest, FollowUp14_plan) {
  Connection connection(*_exchange);
  connection.start();
  Session &receivingSession = connection.createSession(Session::AUTO_ACKNOWLEDGE);

  const bool disableIDs[] = {true, false, true, false};
  const bool disableTimestamps[] = {true, true, false, false};

  for (int transacted = 0; transacted < 2; ++transacted) {
    Session &session = connection.createSession(
        transacted ? Session::SESSION_TRANSACTED : Session::AUTO_ACKNOWLEDGE);
    Destination::Ptr queue = session.createDestination(
        tiny_mq::destination::Queue,
        std::string(CurrentTestName) + (transacted ? "-transacted" : "-ordinary"));
    Producer::Ptr producer = session.createProducer(queue);
    Consumer::Ptr consumer = receivingSession.createConsumer(queue);

    for (int combination = 0; combination < 4; ++combination) {
      producer->setDisableMessageID(disableIDs[combination]);
      producer->setDisableMessageTimestamp(disableTimestamps[combination]);
      EXPECT_EQ(disableIDs[combination], producer->isDisableMessageID());
      EXPECT_EQ(disableTimestamps[combination], producer->isDisableMessageTimestamp());

      for (int persistent = 0; persistent < 2; ++persistent) {
        TextMessage message = session.createTextMessage(
            "header settings", persistent ? Message::PERSISTENT : Message::NOT_PERSISTENT);
        producer->send(message);
        if (transacted) {
          session.commit();
        }

        TextMessage::Ptr received = Message::As<TextMessage>(consumer->recv());
        ASSERT_NE(received, nullptr);
        if (disableIDs[combination]) {
          EXPECT_TRUE(received->jmsHeaders.messageId.empty());
        } else {
          EXPECT_FALSE(received->jmsHeaders.messageId.empty());
          EXPECT_EQ(0u, received->jmsHeaders.messageId.rfind("ID:", 0));
        }
        if (disableTimestamps[combination]) {
          EXPECT_EQ(0, received->jmsHeaders.timestamp);
        } else {
          EXPECT_GT(received->jmsHeaders.timestamp, 0);
        }
      }
    }
  }
}
