#include "class_loader/utility/class_loader_utility.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cyber {
namespace class_loader {
namespace utility {
namespace {

struct FactoryRecord {
  std::string class_name;
  std::string base_class_name;
  std::uint64_t library_token = 0;
  void* (*create_object)() = nullptr;
};

struct LibraryRecord {
  std::uint64_t token = 0;
  std::weak_ptr<LoadedLibrary> library;
};

struct Registry {
  // 加载线程在执行 dlopen 时仍然持有注册表锁，插件的静态注册函数会在同一
  // 线程回调 RegisterFactory。递归互斥量允许这条加载路径重入，同时继续阻止
  // 其他线程同时创建同一个库句柄。
  std::recursive_mutex mutex;
  std::unordered_map<std::string, LibraryRecord> libraries;
  std::vector<FactoryRecord> factories;
};

Registry& GetRegistry() {
  // Registry 必须活到所有动态库析构完成。使用函数内静态指针，避免进程退出时
  // 普通静态对象析构顺序导致 LoadedLibrary 无法回调注册表。
  static Registry* registry = new Registry();
  return *registry;
}

thread_local std::uint64_t current_loading_library_token = 0;

class ActiveLibraryScope {
 public:
  explicit ActiveLibraryScope(const std::uint64_t token)
      : previous_(CurrentLoadingLibraryToken()) {
    SetCurrentLoadingLibraryToken(token);
  }

  ~ActiveLibraryScope() {
    SetCurrentLoadingLibraryToken(previous_);
  }

 private:
  std::uint64_t previous_ = 0;
};

}  // namespace

LoadedLibrary::LoadedLibrary(std::string path, const std::uint64_t token)
    : path_(std::move(path)), token_(token) {}

LoadedLibrary::~LoadedLibrary() {
  // 必须先删除注册表中指向插件代码的工厂记录，再 dlclose。所有返回对象的
  // shared_ptr deleter 都持有 LoadedLibrary，因此这里不会仍有存活对象。
  UnregisterFactory(token_);
  library_.Unload();

  Registry& registry = GetRegistry();
  std::lock_guard<std::recursive_mutex> lock(registry.mutex);
  auto it = registry.libraries.find(path_);
  if (it != registry.libraries.end() && it->second.token == token_) {
    registry.libraries.erase(it);
  }
}

void LoadedLibrary::Load() {
  library_.Load(path_, SharedLibrary::SHLIB_LOCAL);
}

bool LoadedLibrary::IsLoaded() const {
  return library_.IsLoaded();
}

std::string NormalizeLibraryPath(const std::string& path) {
  if (path.empty() || path.find('/') == std::string::npos) {
    // 不含 `/` 的路径依赖动态链接器的库搜索规则，不能直接转换成当前目录
    // 下的绝对路径。
    return path;
  }

  std::error_code error;
  std::filesystem::path absolute =
      std::filesystem::absolute(path, error);
  if (error) {
    return path;
  }
  std::filesystem::path canonical =
      std::filesystem::weakly_canonical(absolute, error);
  return error ? absolute.lexically_normal().string()
               : canonical.string();
}

LoadedLibraryPtr GetOrLoadLibrary(const std::string& raw_path) {
  const std::string path = NormalizeLibraryPath(raw_path);
  Registry& registry = GetRegistry();

  std::lock_guard<std::recursive_mutex> lock(registry.mutex);
  auto existing = registry.libraries.find(path);
  if (existing != registry.libraries.end()) {
    if (auto loaded = existing->second.library.lock()) {
      return loaded;
    }
    registry.libraries.erase(existing);
  }

  static std::atomic<std::uint64_t> next_token{1};
  const std::uint64_t token =
      next_token.fetch_add(1, std::memory_order_relaxed);
  auto loaded = std::make_shared<LoadedLibrary>(path, token);

  try {
    ActiveLibraryScope active_token(token);
    loaded->Load();
  } catch (...) {
    UnregisterFactory(token);
    throw;
  }

  registry.libraries.emplace(
      path, LibraryRecord{token, loaded});
  return loaded;
}

bool IsLibraryLoaded(const std::string& raw_path) {
  const std::string path = NormalizeLibraryPath(raw_path);
  Registry& registry = GetRegistry();
  std::lock_guard<std::recursive_mutex> lock(registry.mutex);
  auto it = registry.libraries.find(path);
  return it != registry.libraries.end() &&
         !it->second.library.expired();
}

void RegisterFactory(const std::string& class_name,
                     const std::string& base_class_name,
                     void* (*create_object)()) {
  if (class_name.empty() || base_class_name.empty() ||
      create_object == nullptr) {
    throw std::invalid_argument("invalid class factory registration");
  }

  const std::uint64_t token = CurrentLoadingLibraryToken();
  if (token == 0) {
    // SharedLibrary 也可以被当作普通 dlopen 封装直接使用。这条路径没有
    // ClassLoader 的卸载和类型所有权，宏产生的静态注册记录无法确定归属，
    // 因此只跳过注册，不能让插件静态构造抛异常终止整个进程。
    return;
  }

  Registry& registry = GetRegistry();
  std::lock_guard<std::recursive_mutex> lock(registry.mutex);
  const auto duplicate = std::find_if(
      registry.factories.begin(), registry.factories.end(),
      [&](const FactoryRecord& record) {
        return record.library_token == token &&
               record.base_class_name == base_class_name &&
               record.class_name == class_name;
      });
  if (duplicate != registry.factories.end()) {
    throw std::runtime_error(
        "duplicate class registration: " + class_name);
  }

  registry.factories.push_back(FactoryRecord{
      class_name, base_class_name, token, create_object});
}

std::vector<std::string> GetValidClassNames(
    const std::string& base_class_name,
    const std::uint64_t library_token) {
  Registry& registry = GetRegistry();
  std::lock_guard<std::recursive_mutex> lock(registry.mutex);
  std::vector<std::string> names;
  for (const auto& record : registry.factories) {
    if (record.library_token == library_token &&
        record.base_class_name == base_class_name) {
      names.emplace_back(record.class_name);
    }
  }
  std::sort(names.begin(), names.end());
  return names;
}

void* CreateObject(const std::string& class_name,
                   const std::string& base_class_name,
                   const std::uint64_t library_token) {
  void* (*create_object)() = nullptr;
  {
    Registry& registry = GetRegistry();
    std::lock_guard<std::recursive_mutex> lock(registry.mutex);
    const auto found = std::find_if(
        registry.factories.begin(), registry.factories.end(),
        [&](const FactoryRecord& record) {
          return record.library_token == library_token &&
                 record.base_class_name == base_class_name &&
                 record.class_name == class_name;
        });
    if (found == registry.factories.end()) {
      return nullptr;
    }
    create_object = found->create_object;
  }

  // 工厂函数只会在对应 LoadedLibrary 仍由调用者或对象持有者保活时调用。
  return create_object == nullptr ? nullptr : create_object();
}

std::uint64_t CurrentLoadingLibraryToken() noexcept {
  return current_loading_library_token;
}

void SetCurrentLoadingLibraryToken(const std::uint64_t token) noexcept {
  current_loading_library_token = token;
}

void UnregisterFactory(const std::uint64_t library_token) {
  Registry& registry = GetRegistry();
  std::lock_guard<std::recursive_mutex> lock(registry.mutex);
  registry.factories.erase(
      std::remove_if(
          registry.factories.begin(), registry.factories.end(),
          [library_token](const FactoryRecord& record) {
            return record.library_token == library_token;
          }),
      registry.factories.end());
}

}  // namespace utility
}  // namespace class_loader
}  // namespace cyber
