#pragma once

#ifndef CYBER_DATA_CHANNEL_BUFFER_H_
#define CYBER_DATA_CHANNEL_BUFFER_H_

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "common/log.h"
#include "data/cache_buffer.h"

namespace cyber {
namespace data {

/**
 * @brief 一个 Channel 数据缓存的读取适配器。
 *
 * ChannelBuffer 不复制消息，也不属于缓存本身。它通过 shared_ptr 持有
 * CacheBuffer<std::shared_ptr<T>>，并负责锁定缓存、检查游标、取出消息。
 *
 * 游标由调用者传入，而不是保存在 ChannelBuffer 内部。原版 DataVisitor 会把
 * next_msg_index_ 保存在访问者对象中，每次 Fetch 成功后由访问者递增。这样
 * 同一个缓存可以同时服务于多个互不影响的读取位置。
 */
template <typename T>
class ChannelBuffer {
 public:
  using BufferType = CacheBuffer<std::shared_ptr<T>>;

  /**
   * @brief 兼容原版的裸指针构造接口。
   *
   * 该构造函数会接管 buffer 的所有权。调用者不能再 delete 它，也不能把同一个
   * 裸指针交给两个 ChannelBuffer，否则会产生两个独立的 shared_ptr 控制块。
   * 新代码应优先使用下面的 shared_ptr 构造重载。
   */
  ChannelBuffer(std::uint64_t channel_id, BufferType* buffer)
      : ChannelBuffer(channel_id, std::shared_ptr<BufferType>(buffer)) {}

  /**
   * @brief 多持有者安全地共享同一个缓存。
   */
  ChannelBuffer(std::uint64_t channel_id, std::shared_ptr<BufferType> buffer)
      : channel_id_(channel_id), buffer_(std::move(buffer)) {}

  /**
   * @brief 按游标读取一条消息。
   *
   * 游标有三种关键状态：
   * - *index == 0：尚未读取过，定位到当前最新消息 Tail()；
   * - *index == Tail() + 1：所有消息都已读完，返回 false；
   * - *index < Head()：游标落后，所需消息已被覆盖，跳到最新消息并输出警告。
   *
   * Fetch 成功后只把消息写入 m，不会自动执行 ++(*index)。调用者处理完消息
   * 后必须自行递增游标，这与原版 DataVisitor 的调用方式一致。
   */
  bool Fetch(std::uint64_t* index, std::shared_ptr<T>& message) {
    if (index == nullptr || !buffer_) {
      return false;
    }

    std::lock_guard<std::mutex> lock(buffer_->Mutex());
    if (buffer_->Empty()) {
      return false;
    }

    const std::uint64_t head = buffer_->Head();
    const std::uint64_t tail = buffer_->Tail();

    if (*index == 0) {
      *index = tail;
    } else if (*index > tail) {
      // Tail() + 1 表示已经消费完毕；比 Tail() + 1 更大则说明调用者传入了
      // 非法游标。两种情况都不读取任何槽位，并保持输出参数不变。
      return false;
    } else if (*index < head) {
      const std::uint64_t dropped = tail - *index;
      AWARN << "channel[" << channel_id_ << "] read buffer overflow, "
            << "drop_message[" << dropped << "] pre_index[" << *index
            << "] current_index[" << tail << "]";
      *index = tail;
    }

    message = buffer_->at(*index);
    return true;
  }

  /**
   * @brief 读取当前最新消息，不修改任何读取游标。
   */
  bool Latest(std::shared_ptr<T>& message) {
    if (!buffer_) {
      return false;
    }

    std::lock_guard<std::mutex> lock(buffer_->Mutex());
    if (buffer_->Empty()) {
      return false;
    }

    message = buffer_->Back();
    return true;
  }

  /**
   * @brief 把缓存中最后 min(当前大小, fetch_size) 条消息追加到 vec。
   *
   * 与原版一致，本函数不会清空 vec，而是在 vec 原有内容后追加；也不修改
   * Fetch 使用的游标。fetch_size 为 0 时返回 true 且不追加任何元素，但缓存
   * 为空时仍返回 false。
   */
  bool FetchMulti(const std::uint64_t fetch_size,
                  std::vector<std::shared_ptr<T>>* vec) {
    if (vec == nullptr || !buffer_) {
      return false;
    }

    std::lock_guard<std::mutex> lock(buffer_->Mutex());
    if (buffer_->Empty()) {
      return false;
    }

    const std::uint64_t count =
        std::min(buffer_->Size(), fetch_size);
    if (count == 0) {
      return true;
    }

    // reserve 的目标是已有元素数加本次追加数量。缓存大小受 size_t 限制，
    // count 不会超过 size_t，因此这里不会发生从大整数到小整数的截断。
    vec->reserve(vec->size() + static_cast<std::size_t>(count));

    const std::uint64_t first = buffer_->Tail() - count + 1U;
    for (std::uint64_t offset = 0; offset < count; ++offset) {
      vec->emplace_back(buffer_->at(first + offset));
    }
    return true;
  }

  std::uint64_t channel_id() const noexcept { return channel_id_; }

  /**
   * @brief 返回底层缓存的共享所有权。
   *
   * 后续 DataDispatcher 会用 weak_ptr 保存这些缓存；只要 DataVisitor 仍持有
   * ChannelBuffer，缓存就不会提前销毁。
   */
  std::shared_ptr<BufferType> Buffer() const { return buffer_; }

 private:
  std::uint64_t channel_id_;
  std::shared_ptr<BufferType> buffer_;
};

}  // namespace data
}  // namespace cyber

#endif  // CYBER_DATA_CHANNEL_BUFFER_H_
