#pragma once

#ifndef CYBER_EVENT_PERF_EVENT_H_
#define CYBER_EVENT_PERF_EVENT_H_

#include <cstdint>
#include <limits>
#include <sstream>
#include <string>

#include "common/global_data.h"

namespace cyber {
namespace event {

enum class EventType {
  SCHED_EVENT = 0,
  TRANS_EVENT = 1,
  TRY_FETCH_EVENT = 3,
};

/**
 * @brief 一条传输链路上的性能采样阶段。
 *
 * 枚举值与 CMW 一致，便于原有日志分析方法继续按数字字段处理。新代码可以
 * 使用 ShowTransPerf 把阶段转换成可读名字。
 */
enum class TransPerf {
  TRANSMIT_BEGIN = 0,
  SERIALIZE = 1,
  SEND = 2,
  MESSAGE_ARRIVE = 3,
  OBTAIN = 4,
  DESERIALIZE = 5,
  DISPATCH = 6,
  NOTIFY = 7,
  FETCH = 8,
  CALLBACK = 9,
  TRANS_END = 10,
};

class EventBase {
 public:
  virtual ~EventBase() = default;
  virtual std::string SerializeToString() const = 0;

  void set_eid(const int event_id) noexcept { eid_ = event_id; }
  void set_etype(const int event_type) noexcept { etype_ = event_type; }
  void set_stamp(const std::uint64_t stamp) noexcept { stamp_ = stamp; }

  virtual void set_cr_id(std::uint64_t) {}
  virtual void set_cr_state(int) {}
  virtual void set_proc_id(int) {}
  virtual void set_fetch_res(int) {}
  virtual void set_msg_seq(std::uint64_t) {}
  virtual void set_channel_id(std::uint64_t) {}
  virtual void set_adder(const std::string&) {}

  int eid() const noexcept { return eid_; }
  int etype() const noexcept { return etype_; }
  std::uint64_t stamp() const noexcept { return stamp_; }

 protected:
  int etype_ = 0;
  int eid_ = 0;
  std::uint64_t stamp_ = 0;
};

/**
 * @brief 传输阶段事件，字段顺序保持 CMW 的制表符文本格式。
 */
class TransportEvent final : public EventBase {
 public:
  TransportEvent() {
    etype_ = static_cast<int>(EventType::TRANS_EVENT);
  }

  std::string SerializeToString() const override {
    std::ostringstream stream;
    stream << etype_ << '\t'
           << eid_ << '\t'
           << common::GlobalData::GetChannelById(channel_id_) << '\t'
           << msg_seq_ << '\t'
           << stamp_ << '\t'
           << adder_;
    return stream.str();
  }

  void set_msg_seq(const std::uint64_t value) override {
    msg_seq_ = value;
  }
  void set_channel_id(const std::uint64_t value) override {
    channel_id_ = value;
  }
  void set_adder(const std::string& value) override {
    adder_ = value;
  }

  static std::string ShowTransPerf(const TransPerf type) {
    switch (type) {
      case TransPerf::TRANSMIT_BEGIN:
        return "TRANSMIT_BEGIN";
      case TransPerf::SERIALIZE:
        return "SERIALIZE";
      case TransPerf::SEND:
        return "SEND";
      case TransPerf::MESSAGE_ARRIVE:
        return "MESSAGE_ARRIVE";
      case TransPerf::OBTAIN:
        return "OBTAIN";
      case TransPerf::DESERIALIZE:
        return "DESERIALIZE";
      case TransPerf::DISPATCH:
        return "DISPATCH";
      case TransPerf::NOTIFY:
        return "NOTIFY";
      case TransPerf::FETCH:
        return "FETCH";
      case TransPerf::CALLBACK:
        return "CALLBACK";
      case TransPerf::TRANS_END:
        return "TRANS_END";
    }
    return "UNKNOWN";
  }

 private:
  std::string adder_ = "-";
  std::uint64_t msg_seq_ = 0;
  std::uint64_t channel_id_ =
      std::numeric_limits<std::uint64_t>::max();
};

/**
 * @brief 协程调度相关的事件记录。
 *
 * CMW 定义了 SCHED_EVENT 类型但未提供具体事件类。这里补齐最小字段，便于
 * Scheduler 在有需要时记录任务 ID、状态和处理器编号。
 */
class SchedEvent final : public EventBase {
 public:
  SchedEvent() {
    etype_ = static_cast<int>(EventType::SCHED_EVENT);
  }

  std::string SerializeToString() const override {
    std::ostringstream stream;
    stream << etype_ << '\t'
           << eid_ << '\t'
           << cr_id_ << '\t'
           << cr_state_ << '\t'
           << proc_id_ << '\t'
           << stamp_;
    return stream.str();
  }

  void set_cr_id(const std::uint64_t value) override {
    cr_id_ = value;
  }
  void set_cr_state(const int value) override {
    cr_state_ = value;
  }
  void set_proc_id(const int value) override {
    proc_id_ = value;
  }

 private:
  std::uint64_t cr_id_ = 0;
  int cr_state_ = 0;
  int proc_id_ = 0;
};

}  // namespace event
}  // namespace cyber

#endif  // CYBER_EVENT_PERF_EVENT_H_
