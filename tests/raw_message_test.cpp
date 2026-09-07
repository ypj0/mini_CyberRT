#include "message/raw_message.h"

#include <cstdint>
#include <cstring>
#include <string>

#include "gtest/gtest.h"

namespace cyber {
namespace message {
namespace {

TEST(RawMessageTest, ConstructorsAndCopy) {
  RawMessage empty;
  EXPECT_TRUE(empty.message.empty());
  EXPECT_EQ(empty.timestamp, 0U);
  EXPECT_EQ(empty.ByteSize(), 0);

  RawMessage with_data("abc");
  EXPECT_EQ(with_data.message, "abc");
  EXPECT_EQ(with_data.timestamp, 0U);

  RawMessage stamped("abc", 12345);
  EXPECT_EQ(stamped.timestamp, 12345U);

  RawMessage copy(stamped);
  EXPECT_EQ(copy.message, stamped.message);
  EXPECT_EQ(copy.timestamp, stamped.timestamp);

  copy.message = "changed";
  EXPECT_EQ(stamped.message, "abc");
}

TEST(RawMessageTest, ArraySerializationChecksBounds) {
  RawMessage message("serialize");
  char output[32]{};

  EXPECT_FALSE(message.SerializeToArray(nullptr, 32));
  EXPECT_FALSE(message.SerializeToArray(output, -1));
  EXPECT_FALSE(message.SerializeToArray(output, 8));
  EXPECT_TRUE(message.SerializeToArray(output, 9));
  EXPECT_EQ(std::memcmp(output, "serialize", 9), 0);

  RawMessage empty;
  EXPECT_TRUE(empty.SerializeToArray(output, 0));
}

TEST(RawMessageTest, StringRoundTrip) {
  RawMessage source("raw-bytes", 88);
  std::string bytes;
  EXPECT_FALSE(source.SerializeToString(nullptr));
  EXPECT_TRUE(source.SerializeToString(&bytes));
  EXPECT_EQ(bytes, "raw-bytes");

  RawMessage destination;
  EXPECT_TRUE(destination.ParseFromString(bytes));
  EXPECT_EQ(destination.message, bytes);
  EXPECT_EQ(destination.timestamp, 0U);
}

TEST(RawMessageTest, ArrayParsingChecksInput) {
  RawMessage message;
  const std::string input = "parse";

  EXPECT_FALSE(message.ParseFromArray(nullptr, input.size()));
  EXPECT_FALSE(message.ParseFromArray(input.data(), 0));
  EXPECT_FALSE(message.ParseFromArray(input.data(), -1));
  EXPECT_TRUE(
      message.ParseFromArray(input.data(), static_cast<int>(input.size())));
  EXPECT_EQ(message.message, input);
}

TEST(RawMessageTest, DescriptorAndTypeName) {
  EXPECT_EQ(RawMessage::TypeName(),
            "apollo.cyber.message.RawMessage");
  ASSERT_NE(RawMessage::descriptor(), nullptr);
  EXPECT_EQ(RawMessage::descriptor()->name(),
            "apollo.cyber.message.RawMessage");
  EXPECT_EQ(RawMessage::descriptor()->full_name(),
            "apollo.cyber.message.RawMessage");
}

}  // namespace
}  // namespace message
}  // namespace cyber
