#pragma once

#ifndef CYBER_MESSAGE_PROTOBUF_FACTORY_H_
#define CYBER_MESSAGE_PROTOBUF_FACTORY_H_

#include <memory>
#include <mutex>
#include <string>

#include "google/protobuf/descriptor.h"
#include "google/protobuf/dynamic_message.h"
#include "google/protobuf/message.h"

#include "proto/proto_desc.pb.h"

namespace cyber {
namespace message {

using cyber::proto::ProtoDesc;
using google::protobuf::Descriptor;
using google::protobuf::DescriptorPool;
using google::protobuf::DynamicMessageFactory;
using google::protobuf::FileDescriptor;
using google::protobuf::FileDescriptorProto;

/**
 * @brief 接收 DescriptorPool 在解析 FileDescriptorProto 时产生的诊断信息。
 *
 * ProtobufFactory 是底层消息库，不应因为一份非法描述符而终止进程。这里只记录
 * 警告并让 BuildFileCollectingErrors 返回 false，调用者通过 bool 判断失败。
 */
class ErrorCollector
    : public google::protobuf::DescriptorPool::ErrorCollector {
 public:
  void AddError(const std::string& filename, const std::string& element_name,
                const google::protobuf::Message* descriptor,
                ErrorLocation location, const std::string& message) override;

  void AddWarning(const std::string& filename, const std::string& element_name,
                  const google::protobuf::Message* descriptor,
                  ErrorLocation location, const std::string& message) override;
};

/**
 * @brief Protobuf 描述符仓库和动态消息工厂。
 *
 * 这个类对应原版 CyberRT 的 ProtobufFactory，解决两个问题：
 * 1. 把收到的 FileDescriptorProto 递归注册到独立的 DescriptorPool；
 * 2. 调用方只有完整类型名、没有生成 C++ 类时，动态创建 google::protobuf::Message。
 *
 * 已链接进程序的生成类型仍优先从 generated_pool 创建。只有当前进程没有对应
 * 生成类时，才使用本对象注册的描述符走 DynamicMessageFactory。
 */
class ProtobufFactory {
 public:
  ~ProtobufFactory();

  // 与 CyberRT 原版一致：create_if_needed == false 时只查询已经创建的实例，
  // 不会为了查询而首次构造单例。
  static ProtobufFactory* Instance(bool create_if_needed = true);
  static void CleanUp() noexcept;

  /**
   * @brief 递归注册 ProtoDesc 字符串及其中的全部依赖。
   *
   * 输入必须是序列化后的 cyber.proto.ProtoDesc。解析失败、依赖缺失或文件描述符
   * 冲突时返回 false。
   */
  bool RegisterMessage(const std::string& proto_desc_str);

  /**
   * @brief 注册一个直接序列化的 FileDescriptorProto。
   *
   * 该接口保留原版 RegisterPythonMessage 名称，但它只处理 Protobuf 文件描述符，
   * 并不依赖 Python 运行时。
   */
  bool RegisterPythonMessage(const std::string& proto_str);

  bool RegisterMessage(const google::protobuf::Message& message);
  bool RegisterMessage(const Descriptor& desc);
  bool RegisterMessage(const FileDescriptorProto& file_desc_proto);

  /**
   * @brief 把一个文件描述符及其全部依赖序列化进 ProtoDesc。
   *
   * 静态接口可用于把生成消息的 schema 发给只认识字节流的对端，再由对端调用
   * ProtobufFactory::GenerateMessageByType 创建动态消息。
   */
  static void GetDescriptorString(const google::protobuf::Message& message,
                                  std::string* desc_str);
  static void GetDescriptorString(const Descriptor* desc,
                                  std::string* desc_str);

  void GetDescriptorString(const std::string& type, std::string* desc_str);

  /**
   * @brief 根据完整类型名创建可写消息。
   *
   * 返回值由调用者 delete，或交给 std::unique_ptr<google::protobuf::Message>。
   * 找不到生成类、注册描述符或原型时返回 nullptr，不抛异常。
   */
  google::protobuf::Message* GenerateMessageByType(
      const std::string& type) const;

  const Descriptor* FindMessageTypeByName(const std::string& type) const;
  const google::protobuf::ServiceDescriptor* FindServiceByName(
      const std::string& name) const;

  // 原版的 Python 工具接口：序列化单个 DescriptorProto，而非完整文件描述符。
  void GetPythonDesc(const std::string& type, std::string* desc_str);

 private:
  ProtobufFactory();
  ProtobufFactory(const ProtobufFactory&) = delete;
  ProtobufFactory& operator=(const ProtobufFactory&) = delete;

  bool RegisterMessage(const ProtoDesc& proto_desc);
  google::protobuf::Message* GetMessageByGeneratedType(
      const std::string& type) const;
  static bool GetProtoDesc(const FileDescriptor* file_desc,
                           ProtoDesc* proto_desc);

  std::mutex register_mutex_;
  std::unique_ptr<DescriptorPool> pool_;
  std::unique_ptr<DynamicMessageFactory> factory_;
};

}  // namespace message
}  // namespace cyber

#endif  // CYBER_MESSAGE_PROTOBUF_FACTORY_H_
