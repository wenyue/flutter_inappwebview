#pragma once

#include <wpe/webkit.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace flutter_inappwebview_plugin::static_document {

// One new network session, WebContext, page and initial navigation per instance.
// The view owns the document and must outlive it. WebKit callbacks run on its loop.
class StaticDocument : public std::enable_shared_from_this<StaticDocument> {
 public:
  using Reply = std::function<void(std::optional<std::string>)>;
  using Dispatch = std::function<void(const std::string&, const std::string&,
                                      const std::string&, const std::string&, Reply)>;

  static bool Available();
  static WebKitWebContext* CreateContext();

  StaticDocument(WebKitWebView* view, Dispatch dispatch, std::function<void()> invalidated);
  ~StaticDocument();
  StaticDocument(const StaticDocument&) = delete;
  StaticDocument& operator=(const StaticDocument&) = delete;

  void Prepare(const std::string& origin, const std::string& entry, const std::string& handler,
               const std::string& bootstrap, std::function<void(bool)> complete);
  void Close();
  bool IsClosed() const { return state_ == State::kClosed; }

 private:
  enum class State { kNew, kProbing, kArmed, kRequested, kResponse, kActive, kClosed };

  bool IsCurrent() const;
  void Invalidate();
  void FinishClose(bool terminate_process);
  static gboolean OnPolicy(WebKitWebView*, WebKitPolicyDecision*, WebKitPolicyDecisionType,
                           StaticDocument*);
  static gboolean OnMessage(WebKitWebView*, WebKitUserMessage*, StaticDocument*);
  static void OnLoad(WebKitWebView*, WebKitLoadEvent, StaticDocument*);
  static void OnUri(WebKitWebView*, GParamSpec*, StaticDocument*);

  WebKitWebView* const view_;
  Dispatch dispatch_;
  std::function<void()> invalidated_;
  std::function<void(bool)> prepared_;
  State state_ = State::kNew;
  std::string origin_;
  std::string entry_;
  std::string handler_;
  guint64 page_ = 0;
  guint64 frame_ = 0;
};

}  // namespace flutter_inappwebview_plugin::static_document
