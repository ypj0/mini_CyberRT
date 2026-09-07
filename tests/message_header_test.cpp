#include "message/message_header.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

#include "gtest/gtest.h"

namespace cyber {
namespace message {
namespace {

TEST(MessageHeaderTest, LayoutAndMagic) {
  static_assert(sizeof(MessageHeader) == 192);

  MessageHeader header;
  EXPECT_TRUE(header.is_magic_num_match("BDACBDAC", 8));
  EXPECT_FALSE(header.is_magic_num_match(nullptr, 0));
  EXPECT_FALSE(header.is_magic_num_match("BDACBDAC", 7));
  EXPECT_FALSE(header.is_magic_num_match("BDACBDAC!", 9));
  EXPECT_FALSE(header.is_magic_num_match("abcdbdac", 8));
}

TEST(MessageHeaderTest, IntegerFieldsRoundTrip) {
  MessageHeader header;

  header.set_seq(0x0123456789ABCDEFULL);
  header.set_timestamp_ns(0xFFFFFFFF00000001ULL);
  header.set_src_id(0x1122334455667788ULL);
  header.set_dst_id(0xAABBCCDDEEFF0011ULL);
  header.set_content_size(0x12345678U);

  EXPECT_EQ(header.seq(), 0x0123456789ABCDEFULL);
  EXPECT_EQ(header.timestamp_ns(), 0xFFFFFFFF00000001ULL);
  EXPECT_EQ(header.src_id(), 0x1122334455667788ULL);
  EXPECT_EQ(header.dst_id(), 0xAABBCCDDEEFF0011ULL);
  EXPECT_EQ(header.content_size(), 0x12345678U);

  header.reset_seq();
  header.reset_timestamp_ns();
  header.reset_src_id();
  header.reset_dst_id();
  header.reset_content_size();
  EXPECT_EQ(header.seq(), 0U);
  EXPECT_EQ(header.timestamp_ns(), 0U);
  EXPECT_EQ(header.src_id(), 0U);
  EXPECT_EQ(header.dst_id(), 0U);
  EXPECT_EQ(header.content_size(), 0U);
}

TEST(MessageHeaderTest, UsesNetworkByteOrder) {
  MessageHeader header;
  header.set_content_size(0x12345678U);

  std::array<unsigned char, sizeof(MessageHeader)> bytes{};
  std::memcpy(bytes.data(), &header, sizeof(header));

  // content_size 是最后一个字段，起始偏移为 188。
  EXPECT_EQ(bytes[188], 0x12U);
  EXPECT_EQ(bytes[189], 0x34U);
  EXPECT_EQ(bytes[190], 0x56U);
  EXPECT_EQ(bytes[191], 0x78U);
}

TEST(MessageHeaderTest, MessageTypeIsNullTerminatedAndBounded) {
  MessageHeader header;
  EXPECT_STREQ(header.msg_type(), "");

  header.set_msg_type(nullptr, 1);
  EXPECT_STREQ(header.msg_type(), "");

  const std::string type = "cyber.message.proto.UnitTest";
  header.set_msg_type(type.data(), type.size());
  EXPECT_STREQ(header.msg_type(), type.c_str());

  const std::string oversized(1000, 'x');
  header.set_msg_type(oversized.data(), oversized.size());
  EXPECT_EQ(std::strlen(header.msg_type()), 128U);
  EXPECT_EQ(std::string(header.msg_type()), std::string(128, 'x'));
}

TEST(MessageHeaderTest, HeaderIsByteCopyable) {
  static_assert(std::is_trivially_copyable_v<MessageHeader>);

  MessageHeader source;
  source.set_seq(42);
  source.set_msg_type("type", 4);

  MessageHeader copy;
  std::memcpy(&copy, &source, sizeof(source));
  EXPECT_EQ(copy.seq(), 42U);
  EXPECT_STREQ(copy.msg_type(), "type");
}

}  // namespace
}  // namespace message
}  // namespace cyber
