#pragma once

#include <string>

namespace flutter_inappwebview_plugin::static_document {

// Keep this protocol private to the two native processes. A page never provides
// its frame, document URL or the WebKit page identifier carried by the message.
inline constexpr char kPrepare[] = "static-document.prepare.v1";
inline constexpr char kReady[] = "static-document.ready.v1";
inline constexpr char kCall[] = "static-document.call.v1";
inline constexpr char kReply[] = "static-document.reply.v1";
inline constexpr char kRejected[] = "static-document.rejected.v1";
inline constexpr size_t kMaxMessageBytes = 1024 * 1024;

inline bool ValidEntry(const std::string& origin, const std::string& url) {
  const std::string prefix = "http://127.0.0.1:";
  if (origin.compare(0, prefix.size(), prefix) != 0) return false;
  const auto port = origin.substr(prefix.size());
  if (port.empty() || port.size() > 5 || port.front() == '0' ||
      port.find_first_not_of("0123456789") != std::string::npos) return false;
  // WebKit canonicalizes the default port away.
  if (port == "80" || std::stoi(port) > 65535) return false;
  if (url.compare(0, origin.size() + 1, origin + "/") != 0) return false;
  auto path = url.substr(origin.size() + 1);
  if (path.empty() || path.back() == '/' || path.find_first_of("?#%\\:") != std::string::npos)
    return false;
  for (unsigned char c : path) {
    if (c < 0x21 || c > 0x7e) return false;
  }
  path = "/" + path + "/";
  return path.find("//") == std::string::npos && path.find("/./") == std::string::npos &&
         path.find("/../") == std::string::npos;
}

}  // namespace flutter_inappwebview_plugin::static_document
