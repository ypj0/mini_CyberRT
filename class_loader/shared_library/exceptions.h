#pragma once

#ifndef CYBER_CLASS_LOADER_SHARED_LIBRARY_EXCEPTIONS_H_
#define CYBER_CLASS_LOADER_SHARED_LIBRARY_EXCEPTIONS_H_

#include <stdexcept>
#include <string>

namespace cyber {
namespace class_loader {

class LibraryAlreadyLoadedException : public std::runtime_error {
 public:
  explicit LibraryAlreadyLoadedException(const std::string& message)
      : std::runtime_error(message) {}
};

class LibraryLoadException : public std::runtime_error {
 public:
  explicit LibraryLoadException(const std::string& message)
      : std::runtime_error(message) {}
};

class SymbolNotFoundException : public std::runtime_error {
 public:
  explicit SymbolNotFoundException(const std::string& message)
      : std::runtime_error(message) {}
};

}  // namespace class_loader
}  // namespace cyber

#endif  // CYBER_CLASS_LOADER_SHARED_LIBRARY_EXCEPTIONS_H_
