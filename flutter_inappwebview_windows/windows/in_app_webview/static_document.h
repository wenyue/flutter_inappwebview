#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_STATIC_DOCUMENT_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_STATIC_DOCUMENT_H_

#include <flutter/method_channel.h>
#include <flutter/standard_method_codec.h>
#include <WebView2.h>
#include <memory>
#include "static_document_policy.h"

namespace flutter_inappwebview_plugin
{
  class InAppWebView;

  // Owned by one view on the WebView2 apartment. Deferred callbacks use weak references
  // so a late platform reply cannot acquire a replacement view or revive a closed session.
  class StaticDocument : public std::enable_shared_from_this<StaticDocument>
  {
  public:
    explicit StaticDocument(InAppWebView& view) : view_(view) {}
    static flutter::EncodableValue support();
    void installGuards();
    void handle(const flutter::MethodCall<flutter::EncodableValue>& call,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
    bool close();

  private:
    using Result = flutter::MethodResult<flutter::EncodableValue>;
    InAppWebView& view_;
    StaticDocumentPolicy policy_;
    std::string version_;
    std::string handler_;
    std::unique_ptr<Result> preparing_;
    bool attempted_ = false;
    bool ready_ = false;
    bool closed_ = false;

    bool configure();
    void prepare(const flutter::EncodableMap& args);
    void finishPreparation(bool success);
    void fail();
    bool isCurrent() const;
    HRESULT request(ICoreWebView2WebResourceRequestedEventArgs* args);
    HRESULT message(ICoreWebView2WebMessageReceivedEventArgs* args);
  };
}
#endif // FLUTTER_INAPPWEBVIEW_PLUGIN_STATIC_DOCUMENT_H_
