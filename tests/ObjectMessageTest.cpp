//
// ObjectMessage tests for tiny-mq (JMS spec 11)
//

#include "ObjectMessageTest.h"
#include "Exchange.h"
#include "Session.h"
#include "Connection.h"
#include "ObjectMessage.h"
#include "TestHelper.h"

using tiny_mq::Connection;
using tiny_mq::Consumer;
using tiny_mq::Destination;
using tiny_mq::Message;
using tiny_mq::ObjectMessage;
using tiny_mq::Producer;
using tiny_mq::Session;

void ObjectMessageTest::SetUp() {
  RemoveTestStorageDir(CurrentTestSuiteStorageDir());
  _exchange = std::make_unique<tiny_mq::Exchange>(CurrentTestSuiteStorageDir());
}
void ObjectMessageTest::TearDown() {
  _exchange.reset();
  RemoveTestStorageDir(CurrentTestSuiteStorageDir());
}

static tiny_mq::BytesVector bv(std::initializer_list<int8_t> b) { return tiny_mq::BytesVector(b); }

// Pure serialization round-trip: body + className survive toBytes/fromBytes.
TEST_F(ObjectMessageTest, testToBytesRoundTrip) {
  ObjectMessage msg(Poco::UUIDGenerator().createRandom(), bv({1, 2, 3, 4, 5}), "com.example.Order");
  auto bytes = msg.toBytes();

  ObjectMessage restored;
  restored.fromBytes(bytes);
  EXPECT_EQ("com.example.Order", restored.className());
  EXPECT_EQ(msg.body(), restored.body());
}

// Empty body and empty className are preserved.
TEST_F(ObjectMessageTest, testEmptyBody) {
  ObjectMessage msg(Poco::UUIDGenerator().createRandom(), {}, "");
  auto bytes = msg.toBytes();
  ObjectMessage restored;
  restored.fromBytes(bytes);
  EXPECT_TRUE(restored.className().empty());
  EXPECT_TRUE(restored.body().empty());
}

// End-to-end persistent send/recv keeps body + className through storage.
TEST_F(ObjectMessageTest, testPersistentSendRecv) {
  Connection connection(*_exchange);
  connection.start();
  Session &session = connection.createSession(Session::AcknowledgeMode::AUTO_ACKNOWLEDGE);
  Destination::Ptr queue = session.createDestination(tiny_mq::destination::Queue, CurrentTestName);
  ASSERT_NE(queue, nullptr);

  Producer::Ptr producer = session.createProducer(queue);
  Consumer::Ptr consumer = session.createConsumer(queue);

  ObjectMessage out = session.createObjectMessage(bv({9, 8, 7}), "com.example.Event", Message::PERSISTENT);
  producer->send(out);

  ObjectMessage::Ptr in = Message::As<ObjectMessage>(consumer->recv());
  ASSERT_NE(in, nullptr);
  EXPECT_EQ(Message::OBJECT_MESSAGE, in->type());
  EXPECT_EQ("com.example.Event", in->className());
  EXPECT_EQ(out.body(), in->body());
  consumer->acknowledgeOn(*in);
}

// REQ-92-1
TEST_F(ObjectMessageTest, FollowUp11_plan) {
  for (bool transacted : {false, true}) {
    for (auto reliability : {Message::PERSISTENT, Message::NOT_PERSISTENT}) {
      Connection connection(*_exchange);
      connection.start();
      Session &sender = connection.createSession(
          transacted ? Session::AcknowledgeMode::SESSION_TRANSACTED
                     : Session::AcknowledgeMode::AUTO_ACKNOWLEDGE);
      Session &receiver = connection.createSession(Session::AcknowledgeMode::AUTO_ACKNOWLEDGE);
      const std::string queueName = std::string(CurrentTestName) +
          (transacted ? "_commit" : "_send") +
          (reliability == Message::PERSISTENT ? "_persistent" : "_nonpersistent");
      Destination::Ptr queue = sender.createDestination(tiny_mq::destination::Queue, queueName);
      ASSERT_NE(queue, nullptr);
      Producer::Ptr producer = sender.createProducer(queue);
      Consumer::Ptr consumer = receiver.createConsumer(queue);
      ASSERT_NE(producer, nullptr);
      ASSERT_NE(consumer, nullptr);

      const auto originalBody = bv({0, -128, 127, -1, 42, 0});
      const std::string originalClassName = "com.example.OpaqueOriginal";
      const auto replacementBody = bv({-7, 0, 19});
      const std::string replacementClassName = "com.example.OpaqueReplacement";
      ObjectMessage out = sender.createObjectMessage(originalBody, originalClassName, reliability);
      producer->send(out);
      if (transacted) {
        sender.commit();
      }
      out.setBody(replacementBody, replacementClassName);
      EXPECT_EQ(replacementBody, out.body());
      EXPECT_EQ(replacementClassName, out.className());

      auto delivered = consumer->recv();
      ASSERT_NE(delivered, nullptr);
      EXPECT_EQ(Message::OBJECT_MESSAGE, delivered->type());
      ObjectMessage::Ptr in = Message::As<ObjectMessage>(delivered);
      ASSERT_NE(in, nullptr);
      EXPECT_EQ(originalBody, in->body());
      EXPECT_EQ(originalClassName, in->className());
      EXPECT_NE(out.body(), in->body());
      EXPECT_NE(out.className(), in->className());
      consumer->acknowledgeOn(*in);
    }
  }
}
