#include "message/protobuf_factory.h"

#include <atomic>
#include <new>
#include <utility>

#include "google/protobuf/descriptor.pb.h"

#include "common/log.h"

namespace cyber {
namespace message {
namespace {

std::atomic<ProtobufFactory*> g_instance{nullptr};
std::once_flag g_instance_once;

}  // namespace

ProtobufFactory* ProtobufFactory::Instance(bool create_if_needed) {
  if (!create_if_needed) {
    return g_instance.load(std::memory_order_acquire);
  }

  // 原版宏在首次创建时使用 call_once，但读取 instance 指针本身没有同步语义。
  // 这里用 release/acquire 配对：一旦调用者看到非空指针，就一定能看到完整
  // 构造后的 DescriptorPool 和 DynamicMessageFactory。
  std::call_once(g_instance_once, [] {
    auto* new_instance = new (std::nothrow) ProtobufFactory();
    g_instance.store(new_instance, std::memory_order_release);
  });
  return g_instance.load(std::memory_order_acquire);
}

void ProtobufFactory::CleanUp() noexcept {
  // 保持原版的生命周期语义：单例在进程退出时由运行时回收。这里不 delete，防止
  // 插件或动态消息仍持有 DescriptorPool 指针时出现悬空描述符。
}

ProtobufFactory::ProtobufFactory()
    : pool_(std::make_unique<DescriptorPool>()),
      factory_(std::make_unique<DynamicMessageFactory>(pool_.get())) {}

ProtobufFactory::~ProtobufFactory() {
  // DynamicMessageFactory 持有池中描述符派生出的原型，必须先于描述符池销毁。
  factory_.reset();
  pool_.reset();
}

bool ProtobufFactory::RegisterMessage(
    const google::protobuf::Message& message) {
  const Descriptor* descriptor = message.GetDescriptor();
  return descriptor != nullptr && RegisterMessage(*descriptor);
}

bool ProtobufFactory::RegisterMessage(const Descriptor& desc) {
  if (desc.file() == nullptr) {
    return false;
  }

  FileDescriptorProto file_desc_proto;
  desc.file()->CopyTo(&file_desc_proto);
  return RegisterMessage(file_desc_proto);
}

bool ProtobufFactory::RegisterMessage(const std::string& proto_desc_str) {
  ProtoDesc proto_desc;
  if (!proto_desc.ParseFromString(proto_desc_str)) {
    return false;
  }
  return RegisterMessage(proto_desc);
}

bool ProtobufFactory::RegisterPythonMessage(const std::string& proto_str) {
  FileDescriptorProto file_desc_proto;
  if (!file_desc_proto.ParseFromString(proto_str)) {
    return false;
  }
  return RegisterMessage(file_desc_proto);
}

bool ProtobufFactory::RegisterMessage(const ProtoDesc& proto_desc) {
  // 依赖必须先注册到池中，否则 BuildFileCollectingErrors 找不到 import 对应的
  // FileDescriptor。dependencies 是递归结构，因此依赖的依赖也会在这里先完成。
  for (int i = 0; i < proto_desc.dependencies_size(); ++i) {
    if (!RegisterMessage(proto_desc.dependencies(i))) {
      return false;
    }
  }

  FileDescriptorProto file_desc_proto;
  if (!file_desc_proto.ParseFromString(proto_desc.desc())) {
    return false;
  }
  return RegisterMessage(file_desc_proto);
}

bool ProtobufFactory::RegisterMessage(
    const FileDescriptorProto& file_desc_proto) {
  ErrorCollector collector;
  std::lock_guard<std::mutex> lock(register_mutex_);

  // 注册会修改 DescriptorPool，DescriptorPool 不保证多个 BuildFile 并发调用
  // 时不会产生重复符号，因此所有写操作都由 register_mutex_ 串行化。
  const FileDescriptor* file_desc =
      pool_->BuildFileCollectingErrors(file_desc_proto, &collector);
  return file_desc != nullptr;
}

bool ProtobufFactory::GetProtoDesc(const FileDescriptor* file_desc,
                                   ProtoDesc* proto_desc) {
  if (file_desc == nullptr || proto_desc == nullptr) {
    return false;
  }

  FileDescriptorProto file_desc_proto;
  file_desc->CopyTo(&file_desc_proto);

  std::string serialized_desc;
  if (!file_desc_proto.SerializeToString(&serialized_desc)) {
    return false;
  }
  proto_desc->set_desc(std::move(serialized_desc));

  for (int i = 0; i < file_desc->dependency_count(); ++i) {
    ProtoDesc* dependency_desc = proto_desc->add_dependencies();
    if (!GetProtoDesc(file_desc->dependency(i), dependency_desc)) {
      return false;
    }
  }
  return true;
}

void ProtobufFactory::GetDescriptorString(const Descriptor* desc,
                                          std::string* desc_str) {
  if (desc == nullptr || desc_str == nullptr) {
    return;
  }

  ProtoDesc proto_desc;
  if (!GetProtoDesc(desc->file(), &proto_desc) ||
      !proto_desc.SerializeToString(desc_str)) {
    AWARN << "Failed to serialize descriptor for [" << desc->name() << "]";
  }
}

void ProtobufFactory::GetDescriptorString(
    const google::protobuf::Message& message, std::string* desc_str) {
  GetDescriptorString(message.GetDescriptor(), desc_str);
}

void ProtobufFactory::GetDescriptorString(const std::string& type,
                                          std::string* desc_str) {
  if (desc_str == nullptr) {
    return;
  }

  // 先生成池查找，再查本工厂的动态池。生成池中的类型无需显式注册。
  const Descriptor* desc =
      DescriptorPool::generated_pool()->FindMessageTypeByName(type);
  if (desc == nullptr) {
    desc = pool_->FindMessageTypeByName(type);
  }
  if (desc != nullptr) {
    GetDescriptorString(desc, desc_str);
  }
}

void ProtobufFactory::GetPythonDesc(const std::string& type,
                                    std::string* desc_str) {
  if (desc_str == nullptr) {
    return;
  }

  const Descriptor* desc = pool_->FindMessageTypeByName(type);
  if (desc == nullptr) {
    return;
  }

  google::protobuf::DescriptorProto descriptor_proto;
  desc->CopyTo(&descriptor_proto);
  descriptor_proto.SerializeToString(desc_str);
}

google::protobuf::Message* ProtobufFactory::GenerateMessageByType(
    const std::string& type) const {
  google::protobuf::Message* generated_message =
      GetMessageByGeneratedType(type);
  if (generated_message != nullptr) {
    return generated_message;
  }

  const Descriptor* descriptor = pool_->FindMessageTypeByName(type);
  if (descriptor == nullptr) {
    return nullptr;
  }

  const google::protobuf::Message* prototype =
      factory_->GetPrototype(descriptor);
  if (prototype == nullptr) {
    return nullptr;
  }
  return prototype->New();
}

google::protobuf::Message* ProtobufFactory::GetMessageByGeneratedType(
    const std::string& type) const {
  const Descriptor* descriptor =
      DescriptorPool::generated_pool()->FindMessageTypeByName(type);
  if (descriptor == nullptr) {
    return nullptr;
  }

  const google::protobuf::Message* prototype =
      google::protobuf::MessageFactory::generated_factory()->GetPrototype(
          descriptor);
  if (prototype == nullptr) {
    return nullptr;
  }
  return prototype->New();
}

const Descriptor* ProtobufFactory::FindMessageTypeByName(
    const std::string& name) const {
  return pool_->FindMessageTypeByName(name);
}

const google::protobuf::ServiceDescriptor* ProtobufFactory::FindServiceByName(
    const std::string& name) const {
  return pool_->FindServiceByName(name);
}

void ErrorCollector::AddError(const std::string& filename,
                              const std::string& element_name,
                              const google::protobuf::Message* descriptor,
                              ErrorLocation location,
                              const std::string& message) {
  (void)element_name;
  (void)descriptor;
  (void)location;
  AWARN << "[" << filename << "] " << message;
}

void ErrorCollector::AddWarning(const std::string& filename,
                                const std::string& element_name,
                                const google::protobuf::Message* descriptor,
                                ErrorLocation location,
                                const std::string& message) {
  (void)element_name;
  (void)descriptor;
  (void)location;
  AWARN << "[" << filename << "] " << message;
}

}  // namespace message
}  // namespace cyber
