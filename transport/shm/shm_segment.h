#pragma once

#ifndef CYBER_TRANSPORT_SHM_SHM_SEGMENT_H_
#define CYBER_TRANSPORT_SHM_SHM_SEGMENT_H_

#include <fcntl.h>
#include <semaphore.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "common/global_data.h"
#include "message/message_traits.h"

namespace cyber {
namespace transport {
namespace shm {

inline constexpr std::uint32_t kShmMagic = 0x434D5732U;  // CMW2
inline constexpr std::uint32_t kShmVersion = 2U;
inline constexpr std::size_t kMaxMessageBytes = 1024U * 1024U;
inline constexpr std::size_t kRingSlotCount = 8U;

constexpr std::size_t AlignUp(const std::size_t value,
                              const std::size_t alignment) {
  return (value + alignment - 1U) / alignment * alignment;
}

/**
 * @brief 每个共享内存段的固定头部，整个头部按 cache line 对齐。
 *
 * write_sequence 表示已经完整发布的消息总数。环形槽中还保留各自最后成功
 * 发布的 sequence，用于确认“这个物理槽当前是否仍装着请求的消息”。
 */
struct alignas(64) ShmHeader {
  std::atomic<std::uint64_t> write_sequence{0};
  std::atomic<std::uint32_t> magic{0};
  std::uint32_t version = 0;
  std::uint32_t slot_count = 0;
  std::uint32_t slot_capacity = 0;
  std::uint32_t reserved0 = 0;
  std::uint32_t reserved1 = 0;
  std::uint64_t reserved2 = 0;
  std::uint64_t reserved3 = 0;
  std::uint64_t reserved4 = 0;
  std::uint64_t reserved5 = 0;
};

/**
 * @brief 单个环形槽的描述和通知元数据。
 *
 * 消息正文不放在这里，而是放在槽描述区域之后、按 slot_capacity 等距排列
 * 的共享内存页中。这样一条消息可以接近 1 MiB，而不需要把正文嵌进每个
 * 描述对象。
 */
struct alignas(64) ShmSlot {
  std::atomic<std::uint64_t> sequence{0};
  std::uint32_t payload_size = 0;
  std::uint32_t reserved0 = 0;
  std::uint64_t sender_id = 0;
  std::uint64_t message_seq = 0;
  std::uint64_t timestamp_ns = 0;
  std::uint64_t reserved1 = 0;
  std::uint64_t reserved2 = 0;
};

static_assert(sizeof(ShmHeader) == 64);
static_assert(sizeof(ShmSlot) == 64);
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

inline constexpr std::size_t kSlotsOffset = AlignUp(sizeof(ShmHeader), 64);
inline constexpr std::size_t kPayloadOffset = AlignUp(
    kSlotsOffset + kRingSlotCount * sizeof(ShmSlot), 64);
inline constexpr std::size_t kSegmentSize =
    kPayloadOffset + kRingSlotCount * kMaxMessageBytes;

enum class ReadStatus : std::uint8_t {
  kOk = 0,
  kNotReady,
  kOverwritten,
  kBusy,
  kCorrupt,
};

struct ReadMetadata {
  std::uint64_t sequence = 0;
  std::uint64_t sender_id = 0;
  std::uint64_t message_seq = 0;
  std::uint64_t timestamp_ns = 0;
};

template <typename MessageT>
std::string SegmentName(const std::uint64_t channel_id) {
  const std::uint64_t type_id =
      common::GlobalData::GenerateHashId(
          message::MessageType<MessageT>());
  char name[64]{};
  std::snprintf(name, sizeof(name), "/mc2_%016llx_%016llx",
                static_cast<unsigned long long>(channel_id),
                static_cast<unsigned long long>(type_id));
  return name;
}

inline std::string NotificationName(const std::string& segment_name) {
  // POSIX 共享内存名和信号量名都是 PID namespace 内的全局资源。去掉段名
  // 开头的 `/mc`，替换为 `/mn`，保证同一段在不同进程算出同一信号量名。
  if (segment_name.size() > 3U && segment_name[0] == '/' &&
      segment_name[1] == 'm' && segment_name[2] == 'c') {
    return "/mn" + segment_name.substr(3);
  }

  std::uint64_t hash = 1469598103934665603ULL;
  for (const unsigned char byte : segment_name) {
    hash ^= byte;
    hash *= 1099511628211ULL;
  }
  char name[48]{};
  std::snprintf(name, sizeof(name), "/mn_%016llx",
                static_cast<unsigned long long>(hash));
  return name;
}

template <typename MessageT>
void RemoveSegment(const std::uint64_t channel_id) {
  const std::string name = SegmentName<MessageT>(channel_id);
  (void)::shm_unlink(name.c_str());
  (void)::sem_unlink(NotificationName(name).c_str());
}

/**
 * @brief 一个带跨进程读写锁和可读通知的 POSIX 共享内存环形队列。
 *
 * 队列按固定槽位循环覆盖。Writer 使用排他 flock 修改整个槽，Reader 使用
 * 共享 flock 复制一条完整消息；flock 绑定打开的文件描述，进程异常退出时
 * 内核会自动释放锁，因此不会把整个 Channel 永久锁死。
 *
 * 同一条消息可以被多个 Receiver 读取。每个 Receiver 自己维护下一次请求的
 * sequence，所以不同 Receiver 不会互相推进读取位置。
 *
 * 命名信号量只承担“有新消息，请来检查”的提醒，不携带业务数据。即使通知
 * 丢失，Receiver 的定时等待也会在一小段时间后重新检查共享队列。
 */
class ShmSegment {
 public:
  ShmSegment() = default;
  ~ShmSegment() { Close(); }

  ShmSegment(const ShmSegment&) = delete;
  ShmSegment& operator=(const ShmSegment&) = delete;

  void Reset() { Close(); }
  bool IsOpen() const noexcept { return mapping_ != nullptr; }

  /**
   * @brief 创建或连接一个共享内存段。
   *
   * 创建者使用 O_EXCL 完成布局初始化和 magic 发布；并发打开者看到 magic
   * 尚未发布时会短暂重试，而不是把一半初始化的共享内存当成有效段。
   */
  bool Open(const std::string& name) {
    Close();

    int descriptor = -1;
    bool created = false;
    for (int attempt = 0; attempt < 2 && descriptor < 0; ++attempt) {
      descriptor =
          ::shm_open(name.c_str(), O_RDWR | O_CREAT | O_EXCL, 0600);
      if (descriptor >= 0) {
        created = true;
        break;
      }
      if (errno != EEXIST) {
        return false;
      }

      descriptor = ::shm_open(name.c_str(), O_RDWR, 0600);
      if (descriptor >= 0) {
        break;
      }
      if (errno != ENOENT) {
        return false;
      }
      // 并发创建者可能刚刚 unlink 了对象，再给创建路径一次机会。
    }
    if (descriptor < 0) {
      return false;
    }

    struct stat status {};
    if (::fstat(descriptor, &status) != 0) {
      ::close(descriptor);
      return false;
    }

    if (created) {
      if (::ftruncate(
              descriptor, static_cast<off_t>(kSegmentSize)) != 0) {
        ::close(descriptor);
        (void)::shm_unlink(name.c_str());
        return false;
      }
    } else if (status.st_size != static_cast<off_t>(kSegmentSize)) {
      // 创建者可能刚完成 O_EXCL 创建，但还没有执行 ftruncate。只在大小仍为
      // 0 时短暂等待，避免把另一个版本的完整共享段误当成初始化中对象。
      bool ready = false;
      for (int attempt = 0; attempt < 100; ++attempt) {
        if (status.st_size == static_cast<off_t>(kSegmentSize)) {
          ready = true;
          break;
        }
        if (status.st_size != 0) {
          break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (::fstat(descriptor, &status) != 0) {
          break;
        }
      }
      if (!ready) {
        ::close(descriptor);
        return false;
      }
    }

    void* mapping =
        ::mmap(nullptr, kSegmentSize, PROT_READ | PROT_WRITE,
               MAP_SHARED, descriptor, 0);
    if (mapping == MAP_FAILED) {
      ::close(descriptor);
      if (created) {
        (void)::shm_unlink(name.c_str());
      }
      return false;
    }

    auto* header = static_cast<ShmHeader*>(mapping);
    if (created) {
      ::new (mapping) ShmHeader();
      auto* slots = reinterpret_cast<ShmSlot*>(
          static_cast<char*>(mapping) + kSlotsOffset);
      for (std::size_t index = 0; index < kRingSlotCount; ++index) {
        ::new (&slots[index]) ShmSlot();
      }

      header->version = kShmVersion;
      header->slot_count =
          static_cast<std::uint32_t>(kRingSlotCount);
      header->slot_capacity =
          static_cast<std::uint32_t>(kMaxMessageBytes);
      header->write_sequence.store(0, std::memory_order_relaxed);
      std::atomic_thread_fence(std::memory_order_release);
      header->magic.store(kShmMagic, std::memory_order_release);
    } else {
      bool initialized = false;
      for (int attempt = 0; attempt < 100; ++attempt) {
        if (header->magic.load(std::memory_order_acquire) ==
            kShmMagic) {
          initialized = true;
          break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      if (!initialized || header->version != kShmVersion ||
          header->slot_count != kRingSlotCount ||
          header->slot_capacity != kMaxMessageBytes) {
        ::munmap(mapping, kSegmentSize);
        ::close(descriptor);
        return false;
      }
    }

    const std::string semaphore_name = NotificationName(name);
    sem_t* semaphore =
        ::sem_open(semaphore_name.c_str(), O_CREAT, 0600, 0);
    if (semaphore == SEM_FAILED) {
      ::munmap(mapping, kSegmentSize);
      ::close(descriptor);
      if (created) {
        (void)::shm_unlink(name.c_str());
      }
      return false;
    }

    fd_ = descriptor;
    mapping_ = mapping;
    semaphore_ = semaphore;
    return true;
  }

  /**
   * @brief 在排他锁内发布一条完整消息，并发送一次可读通知。
   *
   * 返回 false 表示参数非法、段未打开或无法取得跨进程锁。通知失败不改变
   * 消息已经写入共享内存这一事实；Receiver 仍会在定时检查时读到它。
   */
  bool Publish(const char* payload,
               const std::size_t payload_size,
               const std::uint64_t sender_id,
               const std::uint64_t message_seq,
               const std::uint64_t timestamp_ns) {
    if (mapping_ == nullptr || payload == nullptr ||
        payload_size == 0 || payload_size > kMaxMessageBytes) {
      return false;
    }

    std::lock_guard<std::mutex> local_lock(io_mutex_);
    if (!LockExclusive()) {
      return false;
    }

    ShmHeader* header = Header();
    const std::uint64_t latest =
        header->write_sequence.load(std::memory_order_relaxed);
    if (latest == UINT64_MAX) {
      Unlock();
      return false;
    }

    const std::uint64_t sequence = latest + 1U;
    const std::size_t slot_index = static_cast<std::size_t>(
        (sequence - 1U) % header->slot_count);
    ShmSlot* slot = Slot(slot_index);
    slot->sequence.store(0, std::memory_order_relaxed);
    slot->payload_size = static_cast<std::uint32_t>(payload_size);
    slot->sender_id = sender_id;
    slot->message_seq = message_seq;
    slot->timestamp_ns = timestamp_ns;
    std::memcpy(SlotPayload(slot_index), payload, payload_size);

    slot->sequence.store(sequence, std::memory_order_release);
    header->write_sequence.store(sequence, std::memory_order_release);
    Unlock();

    // 数据已经提交。通知只是低延迟唤醒，失败时由 Receiver 的有限超时兜底。
    (void)Notify();
    return true;
  }

  /**
   * @brief 读取指定 sequence 的完整消息。
   *
   * kOverwritten 表示请求的消息已经被新消息覆盖，oldest_sequence 返回当前
   * 仍保留的最旧消息序号。kNotReady 表示该序号还没有发布。调用方据此分别
   * 跳转或等待，不会把半写消息解析出来。
   */
  ReadStatus Read(const std::uint64_t sequence,
                  std::vector<char>* payload,
                  ReadMetadata* metadata,
                  std::uint64_t* oldest_sequence) {
    if (mapping_ == nullptr || payload == nullptr ||
        metadata == nullptr || oldest_sequence == nullptr ||
        sequence == 0) {
      return ReadStatus::kCorrupt;
    }

    std::lock_guard<std::mutex> local_lock(io_mutex_);
    if (!LockShared()) {
      return ReadStatus::kBusy;
    }

    ShmHeader* header = Header();
    const std::uint64_t latest =
        header->write_sequence.load(std::memory_order_acquire);
    if (latest == 0 || sequence > latest) {
      *oldest_sequence = latest == 0 ? 1U : latest + 1U;
      Unlock();
      return ReadStatus::kNotReady;
    }

    const std::uint64_t retained =
        header->slot_count;
    const std::uint64_t oldest =
        latest > retained ? latest - retained + 1U : 1U;
    *oldest_sequence = oldest;
    if (sequence < oldest) {
      Unlock();
      return ReadStatus::kOverwritten;
    }

    const std::size_t slot_index = static_cast<std::size_t>(
        (sequence - 1U) % header->slot_count);
    const ShmSlot* slot = Slot(slot_index);
    if (slot->sequence.load(std::memory_order_acquire) != sequence ||
        slot->payload_size == 0 ||
        slot->payload_size > kMaxMessageBytes) {
      Unlock();
      return ReadStatus::kCorrupt;
    }

    payload->resize(slot->payload_size);
    std::memcpy(payload->data(), SlotPayload(slot_index),
                slot->payload_size);
    metadata->sequence = sequence;
    metadata->sender_id = slot->sender_id;
    metadata->message_seq = slot->message_seq;
    metadata->timestamp_ns = slot->timestamp_ns;
    Unlock();
    return ReadStatus::kOk;
  }

  std::uint64_t LatestSequence() const {
    std::lock_guard<std::mutex> local_lock(io_mutex_);
    if (!LockShared()) {
      return 0;
    }
    const std::uint64_t sequence =
        Header()->write_sequence.load(std::memory_order_acquire);
    Unlock();
    return sequence;
  }

  /**
   * @brief 等待一次可读通知，支持 timeout_ms < 0 表示无限等待。
   */
  bool WaitForNotification(const int timeout_ms) const {
    if (semaphore_ == nullptr || semaphore_ == SEM_FAILED) {
      return false;
    }
    if (timeout_ms < 0) {
      while (::sem_wait(semaphore_) != 0) {
        if (errno != EINTR) {
          return false;
        }
      }
      return true;
    }

    timespec deadline {};
    if (::clock_gettime(CLOCK_REALTIME, &deadline) != 0) {
      return false;
    }
    deadline.tv_sec += timeout_ms / 1000;
    deadline.tv_nsec +=
        static_cast<long>(timeout_ms % 1000) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
      ++deadline.tv_sec;
      deadline.tv_nsec -= 1000000000L;
    }

    while (::sem_timedwait(semaphore_, &deadline) != 0) {
      if (errno == EINTR) {
        continue;
      }
      return false;
    }
    return true;
  }

  bool Notify() const {
    return semaphore_ != nullptr && semaphore_ != SEM_FAILED &&
           ::sem_post(semaphore_) == 0;
  }

 private:
  ShmHeader* Header() const {
    return mapping_ == nullptr
               ? nullptr
               : static_cast<ShmHeader*>(mapping_);
  }

  ShmSlot* Slot(const std::size_t index) const {
    return reinterpret_cast<ShmSlot*>(
               static_cast<char*>(mapping_) + kSlotsOffset) +
           index;
  }

  char* SlotPayload(const std::size_t index) const {
    return static_cast<char*>(mapping_) + kPayloadOffset +
           index * kMaxMessageBytes;
  }

  bool LockExclusive() const {
    if (fd_ < 0) {
      return false;
    }
    while (::flock(fd_, LOCK_EX) != 0) {
      if (errno != EINTR) {
        return false;
      }
    }
    return true;
  }

  bool LockShared() const {
    if (fd_ < 0) {
      return false;
    }
    while (::flock(fd_, LOCK_SH) != 0) {
      if (errno != EINTR) {
        return false;
      }
    }
    return true;
  }

  void Unlock() const {
    if (fd_ >= 0) {
      (void)::flock(fd_, LOCK_UN);
    }
  }

  void Close() {
    if (semaphore_ != nullptr && semaphore_ != SEM_FAILED) {
      (void)::sem_close(semaphore_);
    }
    semaphore_ = nullptr;
    if (mapping_ != nullptr) {
      (void)::munmap(mapping_, kSegmentSize);
    }
    mapping_ = nullptr;
    if (fd_ >= 0) {
      (void)::close(fd_);
    }
    fd_ = -1;
  }

  int fd_ = -1;
  void* mapping_ = nullptr;
  sem_t* semaphore_ = nullptr;
  mutable std::mutex io_mutex_;
};

}  // namespace shm
}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_SHM_SHM_SEGMENT_H_
