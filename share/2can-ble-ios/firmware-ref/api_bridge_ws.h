#pragma once
// ══════════════════════════════════════════════════════════════════════
// api_bridge_ws.h —— 可在 BLE 任务里「重放」现有 /api 路由的 WebServer 子类
// （2CAN 版：照 3CAN api_bridge_ws.h 移植）
//
// 思路：web_api.h 里 150+ 条路由都是 server.on("path", HTTP_GET, handler)，
// handler 通过全局 server 读写（server.hasArg/arg/send/sendContent…）。
// 这里把全局 server 换成 BleWebServer：
//   1) on() 记录每条路由（path/method/handler）；
//   2) BLE 请求到达时，在持有 bleApiExecMutex 的前提下进入 capture 模式：
//      注入合成的 uri/method/query args，调用同一个 handler，
//      把 server.send/sendContent 的输出截获到内存（不经过网络）；
//   3) 正常 HTTP 时所有方法直接透传 WebServer 基类，行为不变。
// 这样 App 通过 BLE 调用的就是设备上同一套 HTTP API，无需重复实现。
// ══════════════════════════════════════════════════════════════════════

#include <WebServer.h>
#include <vector>
#include <utility>

// Web 请求处理与 BLE 接口调用共用同一份全局 server 状态，必须互斥。
static SemaphoreHandle_t bleApiExecMutex = nullptr;

struct BleRoute {
  String path;
  HTTPMethod method;
  WebServer::THandlerFunction handler;
};

struct BleHttpResult {
  bool found = false;
  int status = 0;
  String contentType;
  String body;
};

class BleWebServer : public WebServer {
 public:
  explicit BleWebServer(int port = 80) : WebServer(port) {}

  // ── 路由记录（仅 2/3 参数的 on 重载；4 参数上传路由走基类，BLE 不转发 OTA）──
  using WebServer::on;
  RequestHandler &on(const char *uri, HTTPMethod method, WebServer::THandlerFunction fn) {
    return recordAndRegister(String(uri), method, fn);
  }
  RequestHandler &on(const String &uri, HTTPMethod method, WebServer::THandlerFunction fn) {
    return recordAndRegister(uri, method, fn);
  }
  RequestHandler &on(const char *uri, WebServer::THandlerFunction fn) {
    return recordAndRegister(String(uri), HTTP_ANY, fn);
  }
  RequestHandler &on(const String &uri, WebServer::THandlerFunction fn) {
    return recordAndRegister(uri, HTTP_ANY, fn);
  }

  static std::vector<BleRoute> &routes() {
    static std::vector<BleRoute> list;
    return list;
  }

  // ── 覆写请求上下文（capture 模式返回合成值，否则透传）──
  String uri() const { return capture_ ? captureUri_ : WebServer::uri(); }
  HTTPMethod method() const { return capture_ ? captureMethod_ : WebServer::method(); }
  int args() const { return capture_ ? (int)captureArgs_.size() : WebServer::args(); }
  String argName(int i) const {
    if (!capture_) return WebServer::argName(i);
    if (i < 0 || i >= (int)captureArgs_.size()) return String();
    return captureArgs_[(size_t)i].first;
  }
  String arg(int i) const {
    if (!capture_) return WebServer::arg(i);
    if (i < 0 || i >= (int)captureArgs_.size()) return String();
    return captureArgs_[(size_t)i].second;
  }
  String arg(const String &name) const {
    if (!capture_) return WebServer::arg(name);
    for (const auto &kv : captureArgs_) {
      if (kv.first == name) return kv.second;
    }
    return String();
  }
  bool hasArg(const String &name) const {
    if (!capture_) return WebServer::hasArg(name);
    for (const auto &kv : captureArgs_) {
      if (kv.first == name) return true;
    }
    return false;
  }
  String hostHeader() const { return capture_ ? String("ble.local") : WebServer::hostHeader(); }

  // ── 覆写响应输出（capture 模式截获，否则透传基类）──
  void send(int code, const char *content_type = NULL, const String &content = String("")) {
    if (!capture_) { WebServer::send(code, content_type, content); return; }
    captureSend(code, content_type, content);
  }
  void send(int code, char *content_type, const String &content) {
    if (!capture_) { WebServer::send(code, content_type, content); return; }
    captureSend(code, content_type, content);
  }
  void send(int code, const String &content_type, const String &content) {
    if (!capture_) { WebServer::send(code, content_type, content); return; }
    captureSend(code, content_type.c_str(), content);
  }
  void send(int code, const char *content_type, const char *content) {
    if (!capture_) { WebServer::send(code, content_type, content); return; }
    captureSend(code, content_type, content ? String(content) : String());
  }
  void send(int code, const char *content_type, Stream &stream, size_t content_length = 0) {
    if (!capture_) { WebServer::send(code, content_type, stream, content_length); return; }
    captureSend(code, content_type, String());
  }
  void send_P(int code, PGM_P content_type, PGM_P content) {
    if (!capture_) { WebServer::send_P(code, content_type, content); return; }
    captureSend(code, content_type, content ? String((const char *)content) : String());
  }
  void send_P(int code, PGM_P content_type, PGM_P content, size_t contentLength) {
    if (!capture_) { WebServer::send_P(code, content_type, content, contentLength); return; }
    String s;
    if (content) {
      for (size_t i = 0; i < contentLength; ++i) s += ((const char *)content)[i];
    }
    captureSend(code, content_type, s);
  }
  void setContentLength(const size_t contentLength) {
    if (!capture_) { WebServer::setContentLength(contentLength); return; }
    (void)contentLength;
  }
  void sendHeader(const String &name, const String &value, bool first = false) {
    if (!capture_) { WebServer::sendHeader(name, value, first); return; }
    (void)name; (void)value; (void)first;
  }
  void sendContent(const String &content) {
    if (!capture_) { WebServer::sendContent(content); return; }
    captureAppend(content);
  }
  void sendContent(const char *content, size_t contentLength) {
    if (!capture_) { WebServer::sendContent(content, contentLength); return; }
    String s;
    if (content) {
      for (size_t i = 0; i < contentLength; ++i) s += content[i];
    }
    captureAppend(s);
  }
  void sendContent_P(PGM_P content) {
    if (!capture_) { WebServer::sendContent_P(content); return; }
    captureAppend(content ? String((const char *)content) : String());
  }
  void sendContent_P(PGM_P content, size_t size) {
    if (!capture_) { WebServer::sendContent_P(content, size); return; }
    String s;
    if (content) {
      for (size_t i = 0; i < size; ++i) s += ((const char *)content)[i];
    }
    captureAppend(s);
  }

  // ── capture 模式下 handler 内不能直接重启：响应还没通过 BLE Notify 发出去 ──
  // handler 里用: if (server.captureActive()) { server.deferReboot(); return; }
  // ble_api.h 在 t2BleNotifyLine(resp) 之后再 takeDeferredReboot() → delay → restart。
  bool captureActive() const { return capture_; }
  void deferReboot() { deferredReboot_ = true; }
  bool takeDeferredReboot() {
    const bool v = deferredReboot_;
    deferredReboot_ = false;
    return v;
  }

  // ── BLE 调用入口：解析 path?query、匹配已注册路由、capture 执行 handler ──
  bool invokeBleApi(const String &methodName, const String &pathAndQuery, const String &body,
                    BleHttpResult &out) {
    out = BleHttpResult();
    String path = pathAndQuery;
    String query = String();
    const int q = pathAndQuery.indexOf('?');
    if (q >= 0) {
      path = pathAndQuery.substring(0, q);
      query = pathAndQuery.substring(q + 1);
    }
    if (path.length() == 0) return false;

    HTTPMethod reqMethod = HTTP_GET;
    if (methodName.equalsIgnoreCase("POST")) reqMethod = HTTP_POST;
    else if (methodName.equalsIgnoreCase("PUT")) reqMethod = HTTP_PUT;
    else if (methodName.equalsIgnoreCase("DELETE")) reqMethod = HTTP_DELETE;
    else if (methodName.equalsIgnoreCase("PATCH")) reqMethod = HTTP_PATCH;

    const WebServer::THandlerFunction *handler = nullptr;
    for (const auto &r : routes()) {
      if (r.path != path) continue;
      if (r.method == reqMethod || r.method == HTTP_ANY) { handler = &r.handler; break; }
    }
    if (!handler || !*handler) return false;

    captureArgs_.clear();
    parseArgPairs(query, true);
    if (body.length() > 0u) {
      // 表单正文（a=b&c=d）并入参数；原文同时挂在 plain 上（部分 POST 接口用）
      captureArgs_.push_back(std::make_pair(String("plain"), body));
      if (body[0] != '{' && body.indexOf('=') >= 0) parseArgPairs(body, false);
    }

    captureUri_ = path;
    captureMethod_ = reqMethod;
    captureStatus_ = 0;
    captureType_ = String();
    captureBody_ = String();
    captureStarted_ = false;
    capture_ = true;
    (*handler)();
    capture_ = false;

    out.found = true;
    out.status = captureStatus_ > 0 ? captureStatus_ : 200;
    out.contentType = captureType_;
    out.body = captureBody_;
    return true;
  }

 private:
  bool capture_ = false;
  bool deferredReboot_ = false;
  HTTPMethod captureMethod_ = HTTP_GET;
  String captureUri_;
  std::vector<std::pair<String, String>> captureArgs_;
  int captureStatus_ = 0;
  String captureType_;
  String captureBody_;
  bool captureStarted_ = false;
  static constexpr size_t CAPTURE_BODY_MAX = 30000u;

  RequestHandler &recordAndRegister(const String &uri, HTTPMethod method,
                                    WebServer::THandlerFunction fn) {
    BleRoute r;
    r.path = uri;
    r.method = method;
    r.handler = fn;
    routes().push_back(r);
    return WebServer::on(Uri(uri), method, fn);
  }

  static String urlDecode(const String &in) {
    String out;
    out.reserve(in.length());
    for (size_t i = 0; i < in.length(); ++i) {
      const char c = in[i];
      if (c == '+') { out += ' '; continue; }
      if (c == '%' && i + 2 < in.length()) {
        const int hi = hexVal(in[i + 1]);
        const int lo = hexVal(in[i + 2]);
        if (hi >= 0 && lo >= 0) { out += (char)((hi << 4) | lo); i += 2; continue; }
      }
      out += c;
    }
    return out;
  }
  static int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  }
  void parseArgPairs(const String &s, bool /*fromQuery*/) {
    int start = 0;
    const int n = (int)s.length();
    while (start < n) {
      int end = s.indexOf('&', start);
      if (end < 0) end = n;
      if (end > start) {
        const String pair = s.substring(start, end);
        const int eq = pair.indexOf('=');
        String k, v;
        if (eq >= 0) { k = pair.substring(0, eq); v = pair.substring(eq + 1); }
        else { k = pair; v = String(); }
        k = urlDecode(k);
        v = urlDecode(v);
        if (k.length() > 0u) captureArgs_.push_back(std::make_pair(k, v));
      }
      start = end + 1;
    }
  }
  void captureSend(int code, const char *content_type, const String &content) {
    captureStatus_ = code;
    captureType_ = content_type ? String(content_type) : String("text/plain");
    captureBody_ = content;
    captureStarted_ = true;
    if (captureBody_.length() > CAPTURE_BODY_MAX) captureBody_.remove(CAPTURE_BODY_MAX);
  }
  void captureAppend(const String &s) {
    if (!captureStarted_) { captureStarted_ = true; if (captureStatus_ == 0) captureStatus_ = 200; }
    if (captureBody_.length() >= CAPTURE_BODY_MAX) return;
    size_t room = CAPTURE_BODY_MAX - captureBody_.length();
    if (s.length() <= room) captureBody_ += s;
    else captureBody_ += s.substring(0, room);
  }
};
