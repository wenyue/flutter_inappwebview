#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_WEBVIEW_ENVIRONMENT_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_WEBVIEW_ENVIRONMENT_H_

#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <WebView2.h>
#include <wil/com.h>

#include "../flutter_inappwebview_windows_plugin.h"
#include "controller_usage.h"
#include "webview_environment_channel_delegate.h"
#include "webview_environment_settings.h"

namespace flutter_inappwebview_plugin
{
  class WebViewEnvironment
  {
  public:
    static inline const wchar_t* CLASS_NAME = L"WebViewEnvironment";
    static inline const std::string METHOD_CHANNEL_NAME_PREFIX = "com.pichillilorenzo/flutter_webview_environment_";

    const FlutterInappwebviewWindowsPlugin* plugin;
    std::string id;

    std::shared_ptr<WebViewEnvironmentChannelDelegate> channelDelegate;

    WebViewEnvironment(const FlutterInappwebviewWindowsPlugin* plugin, const std::string& id);
    ~WebViewEnvironment();

    void create(const std::unique_ptr<WebViewEnvironmentSettings> settings, const std::function<void(HRESULT)> completionHandler);
    wil::com_ptr<ICoreWebView2Environment> getEnvironment()
    {
      return environment_;
    }
    // without using a "temp" ICoreWebView2 for CookieManager and other possible usage, the onBrowserProcessExited event will never be called
    void useTempWebView(const std::function<void(wil::com_ptr<ICoreWebView2Controller>, wil::com_ptr<ICoreWebView2>)> completionHandler);
    bool canHostStaticDocument() const
    {
      return exclusiveUserDataFolder_ && observesBrowserExit_ && controllerUsage_.unused();
    }
    bool beginControllerAttempt(bool staticDocument)
    {
      return environment_ && (!staticDocument || canHostStaticDocument()) && controllerUsage_.begin(staticDocument);
    }
    bool retireStaticDocumentEnvironment()
    {
      return exclusiveUserDataFolder_ && controllerUsage_.retire() && environment_;
    }
    bool isInterfaceSupported(const std::string& interfaceName) const;
    void getProcessInfos(const std::function<void(std::vector<std::shared_ptr<BrowserProcessInfo>>)> completionHandler) const;
    std::optional<std::string> getFailureReportFolderPath() const;

  private:
    ControllerUsage controllerUsage_;
    bool exclusiveUserDataFolder_ = false;
    bool observesBrowserExit_ = false;
    wil::com_ptr<ICoreWebView2Environment> environment_;
    EventRegistrationToken processInfosChangedToken_ = { 0 };
    EventRegistrationToken browserProcessExitedToken_ = { 0 };
    EventRegistrationToken newBrowserVersionAvailableToken_ = { 0 };
    WNDCLASS windowClass_ = {};
  };
}
#endif //FLUTTER_INAPPWEBVIEW_PLUGIN_WEBVIEW_ENVIRONMENT_H_