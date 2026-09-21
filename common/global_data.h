#pragma once

#ifndef CYBER_COMMON_GLOBAL_DATA_H_
#define CYBER_COMMON_GLOBAL_DATA_H_

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include "config/cmw_conf.h"

namespace cyber {
namespace common {

/**
 * @brief CMW 风格的进程级基础信息与名称 ID 注册表。
 *
 * GlobalData 提供：
 * - 当前主机名、IP 和进程 ID；
 * - Node、Channel、Task 名称与稳定 ID 的双向映射；
 * - 进程组和组件数量等基础运行信息。
 *
 * 实现使用显式互斥锁保护两个方向的映射，避免名称哈希碰撞时把不同业务对象
 * 错误映射成同一个 ID。ID 初始值由名称的 FNV-1a 哈希得到，发生碰撞时向后
 * 线性探测。
 */
class GlobalData {
 public:
  ~GlobalData();

  static GlobalData* Instance(bool create_if_needed = true);
  static void CleanUp() noexcept {}

  std::int32_t ProcessId() const noexcept { return process_id_; }

  void SetProcessGroup(const std::string& process_group);
  const std::string& ProcessGroup() const noexcept {
    return process_group_;
  }

  void SetComponentNums(std::int32_t component_nums) noexcept {
    component_nums_ = component_nums;
  }
  std::int32_t ComponentNums() const noexcept { return component_nums_; }

  const std::string& HostIp() const noexcept { return host_ip_; }
  const std::string& HostName() const noexcept { return host_name_; }

  /**
   * @brief 读取并替换当前进程配置。
   *
   * 应在其他线程创建 TaskManager、Node 等对象之前调用。读取失败时保留原
   * 配置，避免半解析状态进入运行模块。
   */
  bool LoadConfigFile(const std::string& file_path);
  const config::CmwConfig& Config() const noexcept {
    return config_;
  }

  static std::uint64_t GenerateHashId(const std::string& name) noexcept;

  static std::uint64_t RegisterNode(const std::string& node_name);
  static std::uint64_t RegisterChannel(const std::string& channel_name);
  static std::uint64_t RegisterTaskName(const std::string& task_name);

  static std::string GetNodeById(std::uint64_t id);
  static std::string GetChannelById(std::uint64_t id);
  static std::string GetTaskNameById(std::uint64_t id);

 private:
  GlobalData();
  GlobalData(const GlobalData&) = delete;
  GlobalData& operator=(const GlobalData&) = delete;

  void InitHostInfo();
  void InitConfig();

  std::string host_name_;
  std::string host_ip_;
  std::int32_t process_id_ = 0;
  std::string process_group_;
  std::int32_t component_nums_ = 0;
  config::CmwConfig config_;

  std::mutex registry_mutex_;
  std::unordered_map<std::string, std::uint64_t> node_ids_;
  std::unordered_map<std::uint64_t, std::string> node_names_;
  std::unordered_map<std::string, std::uint64_t> channel_ids_;
  std::unordered_map<std::uint64_t, std::string> channel_names_;
  std::unordered_map<std::string, std::uint64_t> task_ids_;
  std::unordered_map<std::uint64_t, std::string> task_names_;
};

}  // namespace common
}  // namespace cyber

#endif  // CYBER_COMMON_GLOBAL_DATA_H_
