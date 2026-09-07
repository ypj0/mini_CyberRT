#include "message/protobuf_factory.h"

#include <cstdint>
#include <memory>
#include <string>

#include "google/protobuf/descriptor.pb.h"
#include "google/protobuf/reflection.h"
#include "gtest/gtest.h"

#include "tests/protos/unit_test.pb.h"

namespace cyber {
namespace message {
namespace {

TEST(ProtobufFactoryTest, InstanceAndDescriptorRoundTrip) {
  ProtobufFactory* factory = ProtobufFactory::Instance();
  ASSERT_NE(factory, nullptr);
  EXPECT_EQ(ProtobufFactory::Instance(false), factory);

  proto::UnitTest message;
  message.set_class_name("ProtobufFactoryTest");
  message.set_case_name("descriptor_round_trip");

  std::string serialized_proto_desc;
  ProtobufFactory::GetDescriptorString(message, &serialized_proto_desc);
  EXPECT_FALSE(serialized_proto_desc.empty());

  ProtoDesc decoded_proto_desc;
  ASSERT_TRUE(decoded_proto_desc.ParseFromString(serialized_proto_desc));

  FileDescriptorProto decoded_file_desc;
  ASSERT_TRUE(decoded_file_desc.ParseFromString(decoded_proto_desc.desc()));
  EXPECT_EQ(decoded_file_desc.name(), "tests/protos/unit_test.proto");
  EXPECT_EQ(decoded_file_desc.package(), "cyber.message.proto");
  EXPECT_EQ(decoded_file_desc.message_type_size(), 2);
}

TEST(ProtobufFactoryTest, RegistersAllSupportedDescriptorForms) {
  ProtobufFactory* factory = ProtobufFactory::Instance();
  proto::UnitTest message;
  message.set_class_name("class");
  message.set_case_name("case");

  FileDescriptorProto file_desc_proto;
  message.GetDescriptor()->file()->CopyTo(&file_desc_proto);

  std::string file_desc_bytes;
  ASSERT_TRUE(file_desc_proto.SerializeToString(&file_desc_bytes));
  EXPECT_TRUE(factory->RegisterPythonMessage(file_desc_bytes));
  EXPECT_TRUE(factory->RegisterMessage(file_desc_proto));
  EXPECT_TRUE(factory->RegisterMessage(*message.GetDescriptor()));
  EXPECT_TRUE(factory->RegisterMessage(message));

  ProtoDesc proto_desc;
  proto_desc.set_desc(file_desc_bytes);
  std::string proto_desc_bytes;
  ASSERT_TRUE(proto_desc.SerializeToString(&proto_desc_bytes));
  EXPECT_TRUE(factory->RegisterMessage(proto_desc_bytes));

  const Descriptor* found =
      factory->FindMessageTypeByName("cyber.message.proto.UnitTest");
  ASSERT_NE(found, nullptr);
  EXPECT_EQ(found->full_name(), "cyber.message.proto.UnitTest");
  EXPECT_EQ(factory->FindServiceByName("not-a-service"), nullptr);
}

TEST(ProtobufFactoryTest, RejectsMalformedDescriptors) {
  ProtobufFactory* factory = ProtobufFactory::Instance();

  EXPECT_FALSE(factory->RegisterMessage("not-a-proto-desc"));
  EXPECT_FALSE(factory->RegisterPythonMessage("not-a-file-descriptor"));

  FileDescriptorProto invalid_file;
  invalid_file.set_name("cyber/message/tests/missing.proto");
  auto* message = invalid_file.add_message_type();
  message->set_name("MissingDependency");
  auto* field = message->add_field();
  field->set_name("value");
  field->set_number(1);
  field->set_label(
      google::protobuf::FieldDescriptorProto::LABEL_OPTIONAL);
  field->set_type(google::protobuf::FieldDescriptorProto::TYPE_MESSAGE);
  field->set_type_name(".cyber.message.tests.DoesNotExist");
  EXPECT_FALSE(factory->RegisterMessage(invalid_file));
}

TEST(ProtobufFactoryTest, CreatesDynamicMessageWithoutGeneratedClass) {
  FileDescriptorProto file;
  file.set_name("cyber/message/tests/dynamic_message.proto");
  file.set_package("cyber.message.tests");
  file.set_syntax("proto3");

  auto* message = file.add_message_type();
  message->set_name("DynamicMessage");
  auto* field = message->add_field();
  field->set_name("value");
  field->set_number(1);
  field->set_label(
      google::protobuf::FieldDescriptorProto::LABEL_OPTIONAL);
  field->set_type(google::protobuf::FieldDescriptorProto::TYPE_INT32);

  ProtobufFactory* factory = ProtobufFactory::Instance();
  ASSERT_TRUE(factory->RegisterMessage(file));

  const Descriptor* descriptor =
      factory->FindMessageTypeByName("cyber.message.tests.DynamicMessage");
  ASSERT_NE(descriptor, nullptr);
  EXPECT_EQ(descriptor->field_count(), 1);

  std::unique_ptr<google::protobuf::Message> instance(
      factory->GenerateMessageByType(
          "cyber.message.tests.DynamicMessage"));
  ASSERT_NE(instance, nullptr);

  const auto* field_descriptor = descriptor->FindFieldByName("value");
  ASSERT_NE(field_descriptor, nullptr);
  const auto* reflection = instance->GetReflection();
  reflection->SetInt32(instance.get(), field_descriptor, 42);
  EXPECT_EQ(reflection->GetInt32(*instance, field_descriptor), 42);

  EXPECT_EQ(factory->GenerateMessageByType("no.such.Message"), nullptr);
}

TEST(ProtobufFactoryTest, ExportsGeneratedMessageDescriptorByName) {
  ProtobufFactory* factory = ProtobufFactory::Instance();
  std::string descriptor_bytes;

  factory->GetDescriptorString("cyber.message.proto.Chatter",
                               &descriptor_bytes);
  ProtoDesc proto_desc;
  ASSERT_TRUE(proto_desc.ParseFromString(descriptor_bytes));

  FileDescriptorProto file;
  ASSERT_TRUE(file.ParseFromString(proto_desc.desc()));
  EXPECT_EQ(file.name(), "tests/protos/unit_test.proto");
  EXPECT_EQ(file.message_type_size(), 2);
}

}  // namespace
}  // namespace message
}  // namespace cyber
