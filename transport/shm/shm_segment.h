#pragma once

#ifndef CYBER_TRANSPORT_SHM_SHM_SEGMENT_H_
#define CYBER_TRANSPORT_SHM_SHM_SEGMENT_H_

#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#include "common/global_data.h"
#include "message/message_traits.h"

namespace cyber {
namespace transport {
namespace shm {

inline constexpr std::uint32_t kShmMagic = 0x434D5753U;  // CMWS
inline constexpr std::uint32_t kShmVersion = 1U;
inline constexpr std::size_t kMaxMessageBytes = 1024U * 1024U;

/**
 * @brief 跨进程共享内存段固定的头部。
 *
 * generation 是完整消息提交标记，只能由写进程在 payload 写完后更新。读进程
 * 看到 generation 变化后，在共享文件锁内复制完整 payload，再解析消息。
 */
struct alignas(64) ShmHeader {
  std::uint64_t generation = 0;
  std::uint64_t sender_id = 0;
  std::uint64_t message_seq = 0;
  std::uint32_t payload_size = 0;
  std::uint32_t magic = 0;
  std::uint32_t version = 0;
  std::uint32_t reserved = 0;
  std::uint64_t reserved64 = 0;
};

static_assert(sizeof(ShmHeader) == 64);

inline constexpr std::size_t kSegmentSize =
    sizeof(ShmHeader) + kMaxMessageBytes;

template <typename MessageT>
std::string SegmentName(const std::uint64_t channel_id) {
  const std::uint64_t type_id =
      common::GlobalData::GenerateHashId(
          message::MessageType<MessageT>());
  char name[64]{};
  std::snprintf(name, sizeof(name), "/mc_%016llx_%016llx",
                static_cast<unsigned long long>(channel_id),
                static_cast<unsigned long long>(type_id));
  return name;
}

template <typename MessageT>
void RemoveSegment(const std::uint64_t channel_id) {
  ::shm_unlink(SegmentName<MessageT>(channel_id).c_str());
}

/**
 * @brief 一个 POSIX 共享内存段的 RAII 映射。
 */
class ShmSegment {
 public:
  ShmSegment() = default;
  ~ShmSegment() { Close(); }

  ShmSegment(const ShmSegment&) = delete;
  ShmSegment& operator=(const ShmSegment&) = delete;

  void Reset() { Close(); }

  bool Open(const std::string& name) {
    Close();

    const int descriptor =
        ::shm_open(name.c_str(), O_CREAT | O_RDWR, 0600);
    if (descriptor < 0) {
      return false;
    }

    struct stat status {};
    if (::fstat(descriptor, &status) != 0) {
      ::close(descriptor);
      return false;
    }
    if (status.st_size < static_cast<off_t>(kSegmentSize) &&
        ::ftruncate(descriptor, static_cast<off_t>(kSegmentSize)) != 0) {
      ::close(descriptor);
      return false;
    }

    void* mapping =
        ::mmap(nullptr, kSegmentSize, PROT_READ | PROT_WRITE,
               MAP_SHARED, descriptor, 0);
    if (mapping == MAP_FAILED) {
      ::close(descriptor);
      return false;
    }

    fd_ = descriptor;
    mapping_ = mapping;
    return true;
  }

  bool LockExclusive() const {
    return fd_ >= 0 && ::flock(fd_, LOCK_EX) == 0;
  }

  bool LockShared() const {
    return fd_ >= 0 && ::flock(fd_, LOCK_SH) == 0;
  }

  void Unlock() const {
    if (fd_ >= 0) {
      (void)::flock(fd_, LOCK_UN);
    }
  }

  ShmHeader* Header() const {
    return mapping_ == nullptr
               ? nullptr
               : reinterpret_cast<ShmHeader*>(mapping_);
  }

  char* Payload() const {
    return mapping_ == nullptr
               ? nullptr
               : static_cast<char*>(mapping_) + sizeof(ShmHeader);
  }

 private:
  void Close() {
    if (mapping_ != nullptr) {
      ::munmap(mapping_, kSegmentSize);
      mapping_ = nullptr;
    }
    if (fd_ >= 0) {
      ::close(fd_);
      fd_ = -1;
    }
  }

  int fd_ = -1;
  void* mapping_ = nullptr;
};

}  // namespace shm
}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_SHM_SHM_SEGMENT_H_
