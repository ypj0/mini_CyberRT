#pragma once

#ifndef CYBER_BASE_MACROS_H_
#define CYBER_BASE_MACROS_H_

#include <cstddef>
#include <cstdlib>
#include <limits>
#include <new>
#include <thread>
#include <type_traits>

#if defined(__i386__) || defined(__x86_64__) || defined(_M_IX86) || \
    defined(_M_X64)
#include <immintrin.h>
#endif

#if __cplusplus >= 201703L
#define CYBER_INTERNAL_NODISCARD [[nodiscard]]
#else
#define CYBER_INTERNAL_NODISCARD
#endif

namespace cyber {
namespace base {

/**
 * @brief 当前实现假设目标平台使用 64 字节 cache line。
 *
 * 保留该固定值可以保证跨编译单元的结构布局稳定。若未来需要面向 cache line
 * 大小不同的平台，可以改用 std::hardware_destructive_interference_size，
 * 但必须确保所有翻译单元使用相同的 ABI 和编译选项。
 */
constexpr std::size_t kCacheLineSize = 64;

namespace detail {

/**
 * @brief 为 C++14 提供与 std::void_t 等价的类型工具。
 *
 * 使用自定义别名可以让本头文件在 C++14、C++17 和 C++20 下保持相同 API。
 */
template <typename...>
struct VoidTImpl {
  using type = void;
};

template <typename... Types>
using VoidT = typename VoidTImpl<Types...>::type;

/**
 * @brief 检测编译器是否支持 __builtin_expect。
 *
 * GCC 和 Clang 都支持该内建函数。MSVC 及其他编译器退回普通布尔表达式，
 * 因此宏始终只影响优化提示，不改变程序语义。
 */
#if defined(__has_builtin)
#if __has_builtin(__builtin_expect)
#define CYBER_INTERNAL_HAS_BUILTIN_EXPECT 1
#endif
#elif defined(__GNUC__)
#define CYBER_INTERNAL_HAS_BUILTIN_EXPECT 1
#endif

/**
 * @brief 通知处理器当前正在自旋等待。
 *
 * x86 使用 PAUSE，AArch64 使用 YIELD。其他架构调用标准线程让出接口，
 * 避免把某个平台的汇编指令带入不支持的平台。
 */
inline void CpuRelax() noexcept {
#if defined(__i386__) || defined(__x86_64__) || defined(_M_IX86) || \
    defined(_M_X64)
  _mm_pause();
#elif defined(__aarch64__) || defined(__arm64__)
  asm volatile("yield" ::: "memory");
#else
  std::this_thread::yield();
#endif
}

}  // namespace detail

/**
 * @brief 分配原始内存，并在失败时抛出 std::bad_alloc。
 *
 * 该函数与 C 的 malloc 相同，返回未构造的原始存储。对于非平凡类型，调用方
 * 必须使用 placement new 构造对象，并在释放前显式调用析构函数。
 */
CYBER_INTERNAL_NODISCARD inline void* CheckedMalloc(std::size_t size) {
  void* ptr = std::malloc(size);
  if (ptr == nullptr) {
    throw std::bad_alloc();
  }
  return ptr;
}

/**
 * @brief 分配并清零原始内存，同时检查乘法溢出。
 *
 * @throws std::bad_array_new_length 当 num * size 溢出时抛出。
 * @throws std::bad_alloc 当底层 calloc 返回空指针时抛出。
 *
 * 返回的内存同样是原始存储，不会自动构造 T 对象。
 */
CYBER_INTERNAL_NODISCARD inline void* CheckedCalloc(
    std::size_t num, std::size_t size) {
  if (size != 0 && num > std::numeric_limits<std::size_t>::max() / size) {
    throw std::bad_array_new_length();
  }

  void* ptr = std::calloc(num, size);
  if (ptr == nullptr) {
    throw std::bad_alloc();
  }
  return ptr;
}

}  // namespace base
}  // namespace cyber

/**
 * @brief 向后兼容的 cache line 大小宏。
 *
 * 旧代码仍可使用 alignas(CACHELINE_SIZE)，新代码建议直接使用
 * cyber::base::kCacheLineSize。
 */
#define CACHELINE_SIZE ::cyber::base::kCacheLineSize

/**
 * @brief 表示表达式更可能为真。
 *
 * 这只是编译器优化提示，不会改变条件本身的真假。C++20 的 if 语句也可以使用
 * [[likely]]，但保留表达式宏是为了兼容原有 cyber_likely(condition) 调用。
 */
#if defined(CYBER_INTERNAL_HAS_BUILTIN_EXPECT)
#define cyber_likely(expression) (__builtin_expect(!!(expression), 1))
#define cyber_unlikely(expression) (__builtin_expect(!!(expression), 0))
#else
#define cyber_likely(expression) (!!(expression))
#define cyber_unlikely(expression) (!!(expression))
#endif

/**
 * @brief 检测类型 T 是否能够形成成员 func 的地址。
 *
   * 该宏保留了原有 DEFINE_TYPE_TRAIT(name, func) 的使用方式，但内部改用
   * void_t 和 std::true_type/false_type 实现，避免旧式重载探测代码。
 *
 * 注意：它只检测成员是否存在且可取地址，不验证完整函数签名。例如检测到
 * Shutdown 成员，并不自动表示该成员一定可以无参数调用。需要精确验证签名时，
 * C++20 应优先使用 requires 表达式。
 */
#define DEFINE_TYPE_TRAIT(name, func)                              \
  template <typename T, typename = void>                           \
  struct name : std::false_type {};                                \
  template <typename T>                                            \
  struct name<T, ::cyber::base::detail::VoidT<decltype(&T::func)>> \
      : std::true_type {};

/**
 * @brief 兼容旧代码的全局 CPU 自旋提示函数。
 *
 * 新代码可以直接调用 cyber::base::detail::CpuRelax()，或继续使用该名称。
 */
inline void cpu_relax() noexcept { cyber::base::detail::CpuRelax(); }

/**
 * @brief 兼容旧代码的全局 checked allocation 接口。
 */
CYBER_INTERNAL_NODISCARD inline void* CheckedMalloc(std::size_t size) {
  return cyber::base::CheckedMalloc(size);
}

CYBER_INTERNAL_NODISCARD inline void* CheckedCalloc(
    std::size_t num, std::size_t size) {
  return cyber::base::CheckedCalloc(num, size);
}

#undef CYBER_INTERNAL_NODISCARD
#if defined(CYBER_INTERNAL_HAS_BUILTIN_EXPECT)
#undef CYBER_INTERNAL_HAS_BUILTIN_EXPECT
#endif

#endif  // CYBER_BASE_MACROS_H_
