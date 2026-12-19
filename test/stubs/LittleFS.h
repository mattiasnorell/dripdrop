/**
 * In-memory LittleFS stub for native unit testing.
 *
 * Files live in a map for the lifetime of the test binary; call
 * LittleFS.stub_reset() in setUp() to start each test with an empty FS.
 * stub_truncateOnClose simulates a write error that only surfaces when the
 * file is closed (the real VFS buffers small writes until fclose()).
 */
#ifndef LITTLEFS_H_STUB
#define LITTLEFS_H_STUB

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <string>

struct StubFsState {
  std::map<std::string, std::string> files;
  bool truncateOnClose = false;
  std::string failRenameTo;
  size_t writes = 0;
};

inline StubFsState& stubFs() {
  static StubFsState state;
  return state;
}

class File {
public:
  File() {}
  File(const std::string& path, bool writing) : _impl(std::make_shared<Impl>()) {
    _impl->path = path;
    _impl->writing = writing;
    if (!writing) _impl->data = stubFs().files[path];
  }

  operator bool() const { return _impl && _impl->open; }
  void close() { if (_impl) _impl->close(); }

  size_t write(uint8_t c) { return write(&c, 1); }
  size_t write(const uint8_t* buf, size_t len) {
    if (!*this || !_impl->writing) return 0;
    _impl->data.append(reinterpret_cast<const char*>(buf), len);
    return len;
  }
  int read() {
    if (!*this || _impl->pos >= _impl->data.size()) return -1;
    return static_cast<uint8_t>(_impl->data[_impl->pos++]);
  }
  size_t readBytes(char* buf, size_t len) {
    size_t n = 0;
    while (n < len && available()) buf[n++] = static_cast<char>(read());
    return n;
  }
  int available() { return *this ? static_cast<int>(_impl->data.size() - _impl->pos) : 0; }
  size_t size() { return *this ? _impl->data.size() : 0; }
  bool isDirectory() const { return false; }

private:
  struct Impl {
    std::string path;
    std::string data;
    size_t pos = 0;
    bool writing = false;
    bool open = true;
    void close() {
      if (!open) return;
      open = false;
      if (writing) stubFs().files[path] = stubFs().truncateOnClose ? std::string() : data;
    }
    ~Impl() { close(); }
  };
  std::shared_ptr<Impl> _impl;
};

class LittleFSClass {
public:
  void end() {}
  bool begin(bool formatOnFail = false) { (void)formatOnFail; return true; }

  File open(const char* path, const char* mode = "r") {
    bool writing = mode && mode[0] == 'w';
    if (writing) {
      ++stubFs().writes;
      stubFs().files[path] = std::string();  // "w" creates/truncates at open
      return File(path, true);
    }
    if (!exists(path)) return File();
    return File(path, false);
  }
  bool exists(const char* path) { return stubFs().files.count(path) > 0; }
  bool remove(const char* path) { return stubFs().files.erase(path) > 0; }
  bool rename(const char* from, const char* to) {
    if (stubFs().failRenameTo == to) return false;
    auto it = stubFs().files.find(from);
    if (it == stubFs().files.end()) return false;
    std::string data = it->second;
    stubFs().files.erase(it);
    stubFs().files[to] = data;
    return true;
  }

  // Test helpers
  void stub_reset() { stubFs() = StubFsState(); }
  void stub_setTruncateOnClose(bool on) { stubFs().truncateOnClose = on; }
  std::string stub_read(const char* path) { return exists(path) ? stubFs().files[path] : std::string(); }
  void stub_write(const char* path, const std::string& data) { stubFs().files[path] = data; }
};

extern LittleFSClass LittleFS;

#endif // LITTLEFS_H_STUB
