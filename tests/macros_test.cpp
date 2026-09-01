#include "base/macros.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>
#include <type_traits>

namespace cyber {
namespace base {
namespace {

struct TypeWithLess {
  bool operator<(const TypeWithLess&) const { return false; }
};

struct TypeWithoutLess {};

struct TypeWithShutdown {
  void Shutdown() {}
};

DEFINE_TYPE_TRAIT(HasLessForTest, operator<)
DEFINE_TYPE_TRAIT(HasShutdownForTest, Shutdown)

static_assert(HasLessForTest<TypeWithLess>::value);
static_assert(!HasLessForTest<TypeWithoutLess>::value);
static_assert(HasShutdownForTest<TypeWithShutdown>::value);
static_assert(!HasShutdownForTest<TypeWithoutLess>::value);
static_assert(CACHELINE_SIZE == kCacheLineSize);
static_assert(kCacheLineSize == 64);

struct alignas(CACHELINE_SIZE) CacheAlignedStorage {
  std::byte value = std::byte{0};
};

static_assert(alignof(CacheAlignedStorage) == CACHELINE_SIZE);

struct FreeDeleter {
  void operator()(void* ptr) const noexcept { std::free(ptr); }
};

TEST(MacrosTest, LikelihoodHintsPreserveBooleanSemantics) {
  EXPECT_TRUE(cyber_likely(2 + 2 == 4));
  EXPECT_FALSE(cyber_likely(2 + 2 == 5));
  EXPECT_TRUE(cyber_unlikely(2 + 2 == 4));
  EXPECT_FALSE(cyber_unlikely(2 + 2 == 5));
}

TEST(MacrosTest, TypeTraitsDetectAddressableMembers) {
  EXPECT_TRUE(HasLessForTest<TypeWithLess>::value);
  EXPECT_FALSE(HasLessForTest<TypeWithoutLess>::value);
  EXPECT_TRUE(HasShutdownForTest<TypeWithShutdown>::value);
  EXPECT_FALSE(HasShutdownForTest<TypeWithoutLess>::value);
}

TEST(MacrosTest, CpuRelaxCanBeCalledRepeatedly) {
  for (int i = 0; i < 32; ++i) {
    cpu_relax();
  }
}

TEST(MacrosTest, CheckedMallocReturnsWritableStorage) {
  std::unique_ptr<void, FreeDeleter> memory(
      cyber::base::CheckedMalloc(32));

  ASSERT_NE(memory.get(), nullptr);
  auto* bytes = static_cast<std::byte*>(memory.get());
  bytes[0] = std::byte{0x12};
  bytes[31] = std::byte{0x34};
  EXPECT_EQ(bytes[0], std::byte{0x12});
  EXPECT_EQ(bytes[31], std::byte{0x34});
}

TEST(MacrosTest, CheckedCallocReturnsZeroInitializedStorage) {
  constexpr std::size_t kElementCount = 16;
  std::unique_ptr<void, FreeDeleter> memory(
      cyber::base::CheckedCalloc(kElementCount, sizeof(std::byte)));

  ASSERT_NE(memory.get(), nullptr);
  const auto* bytes = static_cast<const std::byte*>(memory.get());
  EXPECT_TRUE(std::all_of(bytes, bytes + kElementCount, [](std::byte value) {
    return value == std::byte{0};
  }));
}

TEST(MacrosTest, CheckedCallocRejectsMultiplicationOverflow) {
  EXPECT_THROW(
      static_cast<void>(cyber::base::CheckedCalloc(
          std::numeric_limits<std::size_t>::max(), 2)),
      std::bad_array_new_length);
}

TEST(MacrosTest, LegacyGlobalAllocationNamesRemainAvailable) {
  std::unique_ptr<void, FreeDeleter> block(::CheckedMalloc(8));
  std::unique_ptr<void, FreeDeleter> zeroed(::CheckedCalloc(2, 4));

  EXPECT_NE(block.get(), nullptr);
  EXPECT_NE(zeroed.get(), nullptr);
}

}  // namespace
}  // namespace base
}  // namespace cyber
