#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_STATIC_DOCUMENT_POLICY_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_STATIC_DOCUMENT_POLICY_H_

#include <cstdint>
#include <string>

namespace flutter_inappwebview_plugin
{
  // Each view owns one document generation. An expired view can never be rearmed.
  class StaticDocumentPolicy
  {
  public:
    static bool validEntry(const std::string& origin, const std::string& entry)
    {
      constexpr char prefix[] = "http://127.0.0.1:";
      constexpr size_t offset = sizeof(prefix) - 1;
      if (origin.compare(0, offset, prefix) != 0 || origin.size() <= offset ||
          origin.size() > offset + 5 || origin[offset] == '0') {
        return false;
      }
      unsigned port = 0;
      for (size_t i = offset; i < origin.size(); ++i) {
        if (origin[i] < '0' || origin[i] > '9') {
          return false;
        }
        port = port * 10 + (origin[i] - '0');
      }
      return port <= 65535 && entry.size() > origin.size() + 1 &&
        entry.compare(0, origin.size() + 1, origin + "/") == 0 &&
        entry.find_first_of("?#\\") == std::string::npos &&
        entry.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
          "-._~:/!$&'()*+,;=@%") == std::string::npos;
    }

    bool prepare(const std::string& origin, const std::string& entry)
    {
      if (phase_ != Phase::blank || !validEntry(origin, entry)) {
        return false;
      }
      origin_ = origin;
      entry_ = entry;
      phase_ = Phase::prepared;
      return true;
    }

    bool arm(const std::string& url, const std::string& method)
    {
      if (phase_ != Phase::prepared || url != entry_ || method != "GET") {
        return false;
      }
      phase_ = Phase::armed;
      return true;
    }

    bool navigate(const std::string& url, bool redirected, uint64_t id)
    {
      if (phase_ != Phase::armed) {
        return false;
      }
      if (redirected || url != entry_) {
        revoke();
        return false;
      }
      navigationId_ = id;
      phase_ = Phase::navigating;
      return true;
    }

    bool allowRequest(const std::string& url, const std::string& method, bool document)
    {
      if (method != "GET") {
        return false;
      }
      if (document) {
        if (phase_ != Phase::navigating || url != entry_) {
          return false;
        }
        phase_ = Phase::requested;
        return true;
      }
      return (phase_ == Phase::requested || phase_ == Phase::active) &&
        url.compare(0, origin_.size() + 1, origin_ + "/") == 0;
    }

    bool commit(const std::string& url, uint64_t id)
    {
      if (phase_ != Phase::requested || url != entry_ || id != navigationId_) {
        revoke();
        return false;
      }
      phase_ = Phase::active;
      return true;
    }

    bool acceptsMessage(const std::string& source, const std::string& current) const
    {
      return phase_ == Phase::active && source == entry_ && current == entry_;
    }

    void revoke() { phase_ = Phase::revoked; }
    bool revoked() const { return phase_ == Phase::revoked; }
    const std::string& entry() const { return entry_; }
    const std::string& origin() const { return origin_; }
    uint64_t navigationId() const { return navigationId_; }

  private:
    enum class Phase { blank, prepared, armed, navigating, requested, active, revoked };
    Phase phase_ = Phase::blank;
    uint64_t navigationId_ = 0;
    std::string origin_;
    std::string entry_;
  };
}
#endif // FLUTTER_INAPPWEBVIEW_PLUGIN_STATIC_DOCUMENT_POLICY_H_
