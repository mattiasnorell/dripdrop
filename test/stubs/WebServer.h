#pragma once
#include "Arduino.h"
#include "WiFi.h"

constexpr int CONTENT_LENGTH_UNKNOWN = -1;
enum UploadStatus { UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END, UPLOAD_FILE_ABORTED };
struct HTTPUpload {
  UploadStatus status = UPLOAD_FILE_START;
  uint8_t buf[8] = {};
  size_t currentSize = 0;
};

class WebServer {
protected:
  struct RequestArgument { String key, value; };
  RequestArgument _currentArgs[1];
  int _currentArgCount = 0;
public:
  int code = 0;
  std::string response;
  HTTPUpload file;
  WebServer(uint16_t) {}
  void request(const char* data) {
    _currentArgCount = data ? 1 : 0;
    _currentArgs[0] = {"plain", data};
    response.clear();
    code = 0;
  }
  String pathArg(int) { return "1"; }
  void send(int status, const char*, const String& body) {
    code = status;
    response = body.c_str();
  }
  void sendHeader(const char*, const char*) {}
  void setContentLength(int) {}
  void sendContent(const String& body) { response += body.c_str(); }
  void sendContent(const char* body, size_t n) { response.append(body, n); }
  WiFiClient client() { return WiFiClient(); }
  HTTPUpload& upload() { return file; }
};
