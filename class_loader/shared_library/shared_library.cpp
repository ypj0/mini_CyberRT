#include "class_loader/shared_library/shared_library.h"

#include <dlfcn.h>

#include <mutex>
#include <utility>

namespace cyber {
namespace class_loader {

SharedLibrary::SharedLibrary(const std::string& path) { Load(path, 0); }

SharedLibrary::SharedLibrary(const std::string& path, const int flags) {
  Load(path, flags);
}

SharedLibrary::~SharedLibrary() { Unload(); }

void SharedLibrary::Load(const std::string& path) { Load(path, 0); }

void SharedLibrary::Load(const std::string& path, const int flags) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (handle_ != nullptr) {
    throw LibraryAlreadyLoadedException(path_);
  }
  if (path.empty()) {
    throw LibraryLoadException("shared library path is empty");
  }

  const int real_flags =
      RTLD_LAZY |
      ((flags & SHLIB_LOCAL) != 0 ? RTLD_LOCAL : RTLD_GLOBAL);
  handle_ = ::dlopen(path.c_str(), real_flags);
  if (handle_ == nullptr) {
    const char* error = ::dlerror();
    throw LibraryLoadException(
        error == nullptr ? path : std::string(error));
  }
  path_ = path;
  flags_ = flags;
}

void SharedLibrary::Unload() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (handle_ == nullptr) {
    return;
  }
  (void)::dlclose(handle_);
  handle_ = nullptr;
}

bool SharedLibrary::IsLoaded() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return handle_ != nullptr;
}

bool SharedLibrary::HasSymbol(const std::string& name) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return handle_ != nullptr &&
         ::dlsym(handle_, name.c_str()) != nullptr;
}

void* SharedLibrary::GetSymbol(const std::string& name) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (handle_ == nullptr) {
    throw SymbolNotFoundException(name);
  }
  void* symbol = ::dlsym(handle_, name.c_str());
  if (symbol == nullptr) {
    const char* error = ::dlerror();
    throw SymbolNotFoundException(
        error == nullptr ? name : std::string(error));
  }
  return symbol;
}

}  // namespace class_loader
}  // namespace cyber
