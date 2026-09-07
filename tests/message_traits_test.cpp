#include "message/message_traits.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <typeinfo>
#include <vector>

#include "gtest/gtest.h"

#include "tests/protos/unit_test.pb.h"

namespace cyber {
namespace message {
namespace {

class PlainData {
 public:
  int value = 7;
};

class CustomMessage {
 public:
  std::size_t ByteSizeLong() const { return content.size(); }

  bool SerializeToArray(void* data, int size) const {
    if (data == nullptr || size < 0 ||
        static_cast<std::size_t>(size) < content.size()) {
      return false;
    }
    std::memcpy(data, content.data(), content.size());
    return true;
  }

  bool SerializeToString(std::string* output) const {
    if (output == nullptr) {
      return false;
    }
    *output = content;
    return true;
  }

  bool ParseFromArray(const void* data, int size) {
    if (data == nullptr || size < 0) {
      return false;
    }
    content.assign(static_cast<const char*>(data),
                   static_cast<std::size_t>(size));
    return true;
  }

  bool ParseFromString(const std::string& input) {
    content = input;
    return true;
  }

  void SetTypeName(const std::string& type) { received_type = type; }
  std::string TypeName() const { return "custom.message"; }

  static void GetDescriptorString(const std::string&,
                                  std::string* descriptor) {
    if (descriptor != nullptr) {
      *descriptor = "custom.descriptor";
    }
  }

  std::string content;
  std::string received_type;
};

class StaticNamedMessage {
 public:
  static std::string TypeName() { return "static.message"; }
};

struct DescriptorLike {
  std::string full_name() const { return "descriptor.full.Name"; }
};

class DescriptorMessage {
 public:
  static const DescriptorLike* descriptor() {
    static const DescriptorLike value;
    return &value;
  }
};

static_assert(ByteSizable<proto::UnitTest>);
static_assert(!ByteSizable<RawMessage>);
static_assert(SerializableMessage<proto::UnitTest>);
static_assert(SerializableMessage<RawMessage>);
static_assert(SerializableMessage<CustomMessage>);
static_assert(!SerializableMessage<PlainData>);
static_assert(HasSerializer<proto::UnitTest>::value);
static_assert(HasSerializer<RawMessage>::value);
static_assert(!HasSerializer<PlainData>::value);
static_assert(HasType<CustomMessage>::value);
static_assert(HasType<StaticNamedMessage>::value);
static_assert(HasGetDescriptorString<CustomMessage>::value);
static_assert(HasDescriptor<RawMessage>::value);
static_assert(ProtobufMessage<proto::UnitTest>);
static_assert(!ProtobufMessage<CustomMessage>);

TEST(MessageTraitsTest, SerializesAndParsesProtobuf) {
  proto::UnitTest source;
  source.set_class_name("MessageTraitsTest");
  source.set_case_name("protobuf_round_trip");

  const int byte_size = ByteSize(source);
  ASSERT_GT(byte_size, 0);
  EXPECT_EQ(FullByteSize(source),
            byte_size + static_cast<int>(sizeof(MessageHeader)));
  EXPECT_EQ(static_cast<int>(source.ByteSizeLong()), byte_size);

  std::string bytes;
  ASSERT_TRUE(SerializeToString(source, &bytes));
  EXPECT_EQ(static_cast<int>(bytes.size()), byte_size);

  proto::UnitTest from_string;
  ASSERT_TRUE(ParseFromString(bytes, &from_string));
  EXPECT_EQ(from_string.class_name(), "MessageTraitsTest");
  EXPECT_EQ(from_string.case_name(), "protobuf_round_trip");

  proto::UnitTest from_array;
  ASSERT_TRUE(ParseFromArray(bytes.data(), static_cast<int>(bytes.size()),
                             &from_array));
  EXPECT_EQ(from_array.class_name(), "MessageTraitsTest");
  EXPECT_EQ(from_array.case_name(), "protobuf_round_trip");
}

TEST(MessageTraitsTest, SupportsCustomAndRawMessages) {
  CustomMessage custom;
  custom.content = "custom bytes";

  std::string bytes;
  ASSERT_TRUE(SerializeToString(custom, &bytes));
  EXPECT_EQ(bytes, custom.content);

  CustomMessage restored;
  ASSERT_TRUE(ParseFromString(bytes, &restored));
  EXPECT_EQ(restored.content, custom.content);
  EXPECT_EQ(ByteSize(custom), 12);

  RawMessage raw("raw bytes");
  std::string raw_string;
  ASSERT_TRUE(SerializeToString(raw, &raw_string));
  EXPECT_EQ(raw_string, "raw bytes");
  EXPECT_EQ(ByteSize(raw), 9);

  RawMessage raw_copy;
  ASSERT_TRUE(ParseFromString(raw_string, &raw_copy));
  EXPECT_EQ(raw_copy.message, raw_string);
}

TEST(MessageTraitsTest, UnsupportedTypesFailWithoutChangingOutput) {
  PlainData data;
  std::string output = "unchanged";
  char array[4] = {'t', 'e', 's', 't'};

  EXPECT_FALSE(SerializeToString(data, &output));
  EXPECT_EQ(output, "unchanged");
  EXPECT_FALSE(SerializeToArray(data, array, sizeof(array)));
  EXPECT_EQ(ByteSize(data), -1);
  EXPECT_EQ(FullByteSize(data), -1);
  EXPECT_FALSE(ParseFromString("payload", &data));
  EXPECT_FALSE(ParseFromArray("payload", 7, &data));

  char hc_buffer[sizeof(MessageHeader)]{};
  EXPECT_FALSE(SerializeToHC(data, hc_buffer, sizeof(hc_buffer)));
  EXPECT_FALSE(ParseFromHC(hc_buffer, sizeof(hc_buffer), &data));
}

TEST(MessageTraitsTest, HandlesNullArguments) {
  proto::UnitTest message;
  // 空的 Protobuf 消息可以零字节输出，因此把消息设为非空，才能验证底层
  // SerializeToArray 对空目标缓冲区返回失败。包装器本身仍然只负责转发。
  message.set_class_name("non-empty");
  std::string bytes;
  char buffer[64]{};

  EXPECT_FALSE(SerializeToString(message, nullptr));
  EXPECT_FALSE(SerializeToArray(message, nullptr, 64));
  EXPECT_FALSE(ParseFromString(bytes,
                               static_cast<proto::UnitTest*>(nullptr)));
  EXPECT_FALSE(ParseFromArray(nullptr, 0, &message));
  EXPECT_FALSE(ParseFromArray(bytes.data(), 0,
                              static_cast<proto::UnitTest*>(nullptr)));
  EXPECT_FALSE(SerializeToHC(message, nullptr, 64));
  EXPECT_FALSE(ParseFromHC(nullptr, 0, &message));
  EXPECT_FALSE(ParseFromHC(
      buffer, sizeof(buffer), static_cast<proto::UnitTest*>(nullptr)));
}

TEST(MessageTraitsTest, ResolvesTypeNamesForAllSupportedShapes) {
  proto::UnitTest protobuf_message;
  EXPECT_EQ(MessageType(protobuf_message), "cyber.message.proto.UnitTest");
  EXPECT_EQ(MessageType<proto::UnitTest>(), "cyber.message.proto.UnitTest");

  CustomMessage custom;
  EXPECT_EQ(MessageType(custom), "custom.message");
  EXPECT_EQ(MessageType<CustomMessage>(), typeid(CustomMessage).name());

  StaticNamedMessage named;
  EXPECT_EQ(MessageType(named), "static.message");
  EXPECT_EQ(MessageType<StaticNamedMessage>(), "static.message");

  RawMessage raw;
  EXPECT_EQ(MessageType(raw), "apollo.cyber.message.RawMessage");
  EXPECT_EQ(MessageType<RawMessage>(), "apollo.cyber.message.RawMessage");

  PlainData plain;
  EXPECT_EQ(MessageType(plain), typeid(PlainData).name());
  EXPECT_EQ(MessageType<PlainData>(), typeid(PlainData).name());
}

TEST(MessageTraitsTest, ResolvesMessageAndDescriptorNames) {
  EXPECT_EQ(GetMessageName<proto::UnitTest>(),
            "cyber.message.proto.UnitTest");
  EXPECT_EQ(GetMessageName<RawMessage>(),
            "apollo.cyber.message.RawMessage");
  EXPECT_EQ(GetMessageName<DescriptorMessage>(), "descriptor.full.Name");
  EXPECT_EQ(GetMessageName<PlainData>(), typeid(PlainData).name());

  EXPECT_EQ((GetFullName<DescriptorMessage, DescriptorLike>()),
            "descriptor.full.Name");
  EXPECT_EQ((GetFullName<PlainData, PlainData>()),
            typeid(PlainData).name());
}

TEST(MessageTraitsTest, GetsDescriptorsThroughCallableTypes) {
  std::string descriptor;
  GetDescriptorString<CustomMessage>("custom", &descriptor);
  EXPECT_EQ(descriptor, "custom.descriptor");

  descriptor.clear();
  GetDescriptorString<proto::UnitTest>("cyber.message.proto.UnitTest",
                                       &descriptor);
  EXPECT_FALSE(descriptor.empty());

  descriptor.clear();
  GetDescriptorString<RawMessage>("cyber.message.proto.UnitTest",
                                  &descriptor);
  EXPECT_FALSE(descriptor.empty());

  descriptor = "unchanged";
  GetDescriptorString<PlainData>("plain", &descriptor);
  EXPECT_EQ(descriptor, "unchanged");

  PlainData plain;
  GetDescriptorString(plain, &descriptor);
  EXPECT_EQ(descriptor, "unchanged");
}

TEST(MessageTraitsTest, HeaderContentRoundTrip) {
  proto::Chatter source;
  source.set_timestamp(12345);
  source.set_seq(7);
  source.set_content("chatter payload");

  const int total_size = FullByteSize(source);
  std::vector<char> buffer(static_cast<std::size_t>(total_size));
  ASSERT_TRUE(SerializeToHC(source, buffer.data(), total_size));

  MessageHeader header;
  std::memcpy(&header, buffer.data(), sizeof(header));
  EXPECT_TRUE(header.is_magic_num_match("BDACBDAC", 8));
  EXPECT_STREQ(header.msg_type(), "cyber.message.proto.Chatter");
  EXPECT_EQ(header.content_size(),
            static_cast<std::uint32_t>(source.ByteSizeLong()));

  proto::Chatter from_protobuf;
  ASSERT_TRUE(ParseFromHC(buffer.data(), total_size, &from_protobuf));
  EXPECT_EQ(from_protobuf.timestamp(), 12345U);
  EXPECT_EQ(from_protobuf.seq(), 7U);
  EXPECT_EQ(from_protobuf.content(), "chatter payload");

  RawMessage from_raw;
  ASSERT_TRUE(ParseFromHC(buffer.data(), total_size, &from_raw));
  std::string expected;
  ASSERT_TRUE(SerializeToString(source, &expected));
  EXPECT_EQ(from_raw.message, expected);
}

TEST(MessageTraitsTest, HeaderContentRejectsTruncatedOrCorruptedInput) {
  proto::Chatter source;
  source.set_timestamp(1);

  const int total_size = FullByteSize(source);
  std::vector<char> valid(static_cast<std::size_t>(total_size));
  ASSERT_TRUE(SerializeToHC(source, valid.data(), total_size));

  proto::Chatter parsed;
  EXPECT_FALSE(ParseFromHC(valid.data(), total_size - 1, &parsed));

  std::vector<char> truncated(static_cast<std::size_t>(total_size - 1), 0x5A);
  EXPECT_FALSE(SerializeToHC(source, truncated.data(), total_size - 1));
  for (char byte : truncated) {
    EXPECT_EQ(byte, 0x5A);
  }

  std::vector<char> wrong_magic = valid;
  wrong_magic[0] = 'X';
  EXPECT_FALSE(ParseFromHC(wrong_magic.data(), total_size, &parsed));

  std::vector<char> oversized = valid;
  MessageHeader header;
  header.set_content_size(static_cast<std::uint32_t>(total_size));
  std::memcpy(oversized.data(), &header, sizeof(header));
  EXPECT_FALSE(ParseFromHC(oversized.data(), total_size, &parsed));
}

TEST(MessageTraitsTest, HeaderContentRestoresTypeName) {
  CustomMessage source;
  source.content = "content";

  const int total_size = FullByteSize(source);
  std::vector<char> buffer(static_cast<std::size_t>(total_size));
  ASSERT_TRUE(SerializeToHC(source, buffer.data(), total_size));

  CustomMessage restored;
  ASSERT_TRUE(ParseFromHC(buffer.data(), total_size, &restored));
  EXPECT_EQ(restored.content, "content");
  EXPECT_EQ(restored.received_type, "custom.message");
}

TEST(MessageTraitsTest, HeaderContentSupportsRawMessage) {
  proto::Chatter source;
  source.set_timestamp(99);
  source.set_content("wrapped protobuf bytes");

  RawMessage raw;
  ASSERT_TRUE(SerializeToString(source, &raw.message));

  const int total_size = FullByteSize(raw);
  std::vector<char> buffer(static_cast<std::size_t>(total_size));
  ASSERT_TRUE(SerializeToHC(raw, buffer.data(), total_size));

  MessageHeader header;
  std::memcpy(&header, buffer.data(), sizeof(header));
  EXPECT_STREQ(header.msg_type(), "apollo.cyber.message.RawMessage");

  proto::Chatter restored;
  ASSERT_TRUE(ParseFromHC(buffer.data(), total_size, &restored));
  EXPECT_EQ(restored.timestamp(), 99U);
  EXPECT_EQ(restored.content(), "wrapped protobuf bytes");
}

}  // namespace
}  // namespace message
}  // namespace cyber
