#include "class_loader/class_loader.h"

#include <utility>

namespace cyber {
namespace class_loader {

ClassLoader::ClassLoader(const std::string& library_path)
    : library_path_(library_path) {
  (void)LoadLibrary();
}

ClassLoader::~ClassLoader() {
  std::lock_guard<std::mutex> lock(mutex_);
  loadlib_ref_count_ = 0;
  library_.reset();
}

bool ClassLoader::LoadLibrary() {
  std::lock_guard<std::mutex> lock(mutex_);
  try {
    auto library = utility::GetOrLoadLibrary(library_path_);
    if (library == nullptr || !library->IsLoaded()) {
      return false;
    }
    library_ = std::move(library);
    ++loadlib_ref_count_;
    return true;
  } catch (...) {
    return false;
  }
}

int ClassLoader::UnloadLibrary() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (loadlib_ref_count_ <= 0) {
    return 0;
  }
  --loadlib_ref_count_;
  if (loadlib_ref_count_ == 0) {
    library_.reset();
  }
  return loadlib_ref_count_;
}

bool ClassLoader::IsLibraryLoaded() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return library_ != nullptr && library_->IsLoaded();
}

utility::LoadedLibraryPtr ClassLoader::EnsureLibraryLoaded() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (library_ != nullptr && library_->IsLoaded()) {
      return library_;
    }
  }
  if (!LoadLibrary()) {
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  return library_;
}

}  // namespace class_loader
}  // namespace cyber
