#include "platform/FileMapping.hpp"

#include <cstdint>
#include <memory>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace vkr {

auto MappedFile::Open(const std::string &path) -> std::shared_ptr<const MappedFile> {
#ifdef _WIN32
  const HANDLE file = CreateFileA(path.c_str(), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return nullptr;
  }
  LARGE_INTEGER file_size{};
  if (GetFileSizeEx(file, &file_size) == 0 || file_size.QuadPart < 0
      || static_cast<std::uint64_t>(file_size.QuadPart) > SIZE_MAX) {
    CloseHandle(file);
    return nullptr;
  }
  if (file_size.QuadPart == 0) {
    CloseHandle(file);
    return std::shared_ptr<const MappedFile>(new MappedFile(nullptr, 0));
  }
  const HANDLE mapping = CreateFileMappingA(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
  CloseHandle(file);
  if (mapping == nullptr) {
    return nullptr;
  }
  const void *view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
  CloseHandle(mapping);
  if (view == nullptr) {
    return nullptr;
  }
  return std::shared_ptr<const MappedFile>(new MappedFile(
      static_cast<const std::byte *>(view), static_cast<std::size_t>(file_size.QuadPart)));
#else
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return nullptr;
  }
  struct stat st{};
  if (fstat(fd, &st) != 0 || st.st_size < 0 || static_cast<std::uint64_t>(st.st_size) > SIZE_MAX) {
    close(fd);
    return nullptr;
  }
  const auto size = static_cast<std::size_t>(st.st_size);
  if (size == 0) {
    close(fd);
    return std::shared_ptr<const MappedFile>(new MappedFile(nullptr, 0));
  }
  void *view = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (view == MAP_FAILED) {
    return nullptr;
  }
  return std::shared_ptr<const MappedFile>(
      new MappedFile(static_cast<const std::byte *>(view), size));
#endif
}

MappedFile::~MappedFile() {
  if (data_ == nullptr) {
    return;
  }
#ifdef _WIN32
  UnmapViewOfFile(data_);
#else
  munmap(const_cast<std::byte *>(data_), size_);
#endif
}

}  // namespace vkr
