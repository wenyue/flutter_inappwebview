#include <nlohmann/json.hpp>
#include <wil/wrl.h>

#include "../utils/flutter.h"
#include "../utils/strconv.h"
#include "../webview_environment/webview_environment_manager.h"
#include "in_app_webview.h"
#include "static_document.h"

namespace flutter_inappwebview_plugin
{
  using Microsoft::WRL::Callback;
  using nlohmann::json;

  namespace
  {
    flutter::EncodableMap report(const std::string& version)
    {
      using Value = flutter::EncodableValue;
      return {
        {Value("protocol"), Value(1)}, {Value("engine"), Value("webview2")}, {Value("version"), Value(version)},
        {Value("features"), make_fl_value(std::vector<std::string>{ "mainFrameBridge", "originBoundBridge",
          "topLevelNavigationPolicy", "newWindowPolicy", "downloadPolicy", "isolatedStorage" })}
      };
    }

    std::string currentUrl(ICoreWebView2* webView)
    {
      wil::unique_cotaskmem_string uri;
      return webView && SUCCEEDED(webView->get_Source(&uri)) && uri ? wide_to_utf8(uri.get()) : "";
    }

    std::string field(const flutter::EncodableMap& args, const char* key)
    {
      return get_fl_map_value<std::string>(args, key, "");
    }
  }

  flutter::EncodableValue StaticDocument::support()
  {
    auto version = WebViewEnvironmentManager::getAvailableVersion(std::nullopt);
    // Runtime 131 introduced the screen capture guard on ICoreWebView2_27.
    // Preparation separately checks the interfaces on the actual private controller.
    if (!version || WebViewEnvironmentManager::compareBrowserVersions(*version, "131.0.2903.40").value_or(-1) < 0) {
      return flutter::EncodableValue();
    }
    return flutter::EncodableValue(report(*version));
  }

  void StaticDocument::installGuards()
  {
    if (!view_.webView || !configure()) {
      policy_.revoke();
    }
  }

  bool StaticDocument::configure()
  {
    auto core = view_.webView.try_query<ICoreWebView2_27>();
    auto controller = view_.webViewController.try_query<ICoreWebView2Controller4>();
    wil::com_ptr<ICoreWebView2Profile> profile;
    wil::com_ptr<ICoreWebView2Settings> settings;
    BOOL privateMode = FALSE;
    if (!core || !controller || FAILED(core->get_Profile(&profile)) || !profile ||
        FAILED(profile->get_IsInPrivateModeEnabled(&privateMode)) || !privateMode ||
        FAILED(controller->put_AllowExternalDrop(FALSE)) ||
        FAILED(core->get_Settings(&settings)) || !settings) {
      return false;
    }

    auto controls = settings.try_query<ICoreWebView2Settings6>();
    if (!controls || FAILED(controls->put_IsScriptEnabled(TRUE)) ||
        FAILED(controls->put_IsWebMessageEnabled(TRUE)) ||
        FAILED(controls->put_AreHostObjectsAllowed(FALSE)) ||
        FAILED(controls->put_AreDevToolsEnabled(FALSE)) ||
        FAILED(controls->put_AreDefaultContextMenusEnabled(FALSE)) ||
        FAILED(controls->put_AreDefaultScriptDialogsEnabled(FALSE)) ||
        FAILED(controls->put_IsBuiltInErrorPageEnabled(FALSE)) ||
        FAILED(controls->put_AreBrowserAcceleratorKeysEnabled(FALSE)) ||
        FAILED(controls->put_IsSwipeNavigationEnabled(FALSE)) ||
        FAILED(controls->put_IsGeneralAutofillEnabled(FALSE)) ||
        FAILED(controls->put_IsPasswordAutosaveEnabled(FALSE))) {
      return false;
    }

    // All registrations live for exactly the lifetime of this controller.
    auto weak = weak_from_this();
    EventRegistrationToken token{};
    if (FAILED(core->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
        [weak](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
          const auto self = weak.lock();
          wil::unique_cotaskmem_string uri;
          BOOL redirected = TRUE;
          UINT64 id;
          if (self && SUCCEEDED(args->get_Uri(&uri)) && uri &&
              SUCCEEDED(args->get_IsRedirected(&redirected)) && SUCCEEDED(args->get_NavigationId(&id)) &&
              self->policy_.navigate(wide_to_utf8(uri.get()), redirected != FALSE, id)) {
            return S_OK;
          }
          return args->put_Cancel(TRUE);
        }).Get(), &token)) ||
        FAILED(core->add_FrameNavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
          [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
            return args->put_Cancel(TRUE);
          }).Get(), &token)) ||
        FAILED(core->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
            return args->put_Handled(TRUE);
          }).Get(), &token)) ||
        FAILED(core->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>(
          [](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) {
            return args->put_Cancel(TRUE);
          }).Get(), &token)) ||
        FAILED(core->add_SaveAsUIShowing(Callback<ICoreWebView2SaveAsUIShowingEventHandler>(
          [](ICoreWebView2*, ICoreWebView2SaveAsUIShowingEventArgs* args) {
            return args->put_Cancel(TRUE);
          }).Get(), &token)) ||
        FAILED(core->add_ScreenCaptureStarting(Callback<ICoreWebView2ScreenCaptureStartingEventHandler>(
          [](ICoreWebView2*, ICoreWebView2ScreenCaptureStartingEventArgs* args) {
            return args->put_Cancel(TRUE);
          }).Get(), &token)) ||
        FAILED(core->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args) {
            return args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
          }).Get(), &token)) ||
        FAILED(core->add_LaunchingExternalUriScheme(Callback<ICoreWebView2LaunchingExternalUriSchemeEventHandler>(
          [](ICoreWebView2*, ICoreWebView2LaunchingExternalUriSchemeEventArgs* args) {
            return args->put_Cancel(TRUE);
          }).Get(), &token))) {
      return false;
    }

    if (FAILED(core->AddWebResourceRequestedFilterWithRequestSourceKinds(L"*",
          COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL, COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL)) ||
        FAILED(core->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
          [weak](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) {
            const auto self = weak.lock();
            return self ? self->request(args) : E_ABORT;
          }).Get(), &token)) ||
        FAILED(core->add_ContentLoading(Callback<ICoreWebView2ContentLoadingEventHandler>(
          [weak](ICoreWebView2*, ICoreWebView2ContentLoadingEventArgs* args) -> HRESULT {
            auto self = weak.lock();
            BOOL error = TRUE;
            UINT64 id;
            if (self && (FAILED(args->get_IsErrorPage(&error)) || error || FAILED(args->get_NavigationId(&id)) ||
                !self->policy_.commit(currentUrl(self->view_.webView.get()), id))) {
              self->fail();
            }
            return S_OK;
          }).Get(), &token)) ||
        FAILED(core->add_SourceChanged(Callback<ICoreWebView2SourceChangedEventHandler>(
          [weak](ICoreWebView2*, ICoreWebView2SourceChangedEventArgs*) -> HRESULT {
            auto self = weak.lock();
            if (self && currentUrl(self->view_.webView.get()) != self->policy_.entry()) {
              self->fail();
            }
            return S_OK;
          }).Get(), &token)) ||
        FAILED(core->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
          [weak](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
            auto self = weak.lock();
            UINT64 id;
            BOOL success = FALSE;
            if (!self || self->closed_) {
              return S_OK;
            }
            if (FAILED(args->get_NavigationId(&id))) {
              self->fail();
            }
            else if (id == self->policy_.navigationId()) {
              if (FAILED(args->get_IsSuccess(&success)) || !success || !self->isCurrent()) {
                self->fail();
              }
              else {
                self->view_.channelDelegate->onLoadStop(self->policy_.entry());
              }
            }
            return S_OK;
          }).Get(), &token)) ||
        FAILED(core->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
          [weak](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*) -> HRESULT {
            if (auto self = weak.lock()) {
              self->policy_.revoke();
              self->finishPreparation(false);
              if (self->view_.channelDelegate && !self->closed_) {
                self->view_.channelDelegate->onRenderProcessGone(std::make_shared<RenderProcessGoneDetail>(true));
              }
            }
            return S_OK;
          }).Get(), &token))) {
      return false;
    }

    // CoreWebView2 delivers the top-level sender. No frame-level listener is registered.
    return SUCCEEDED(core->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
      [weak](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) {
        auto self = weak.lock();
        return self ? self->message(args) : S_OK;
      }).Get(), &token));
  }

  HRESULT StaticDocument::request(ICoreWebView2WebResourceRequestedEventArgs* args)
  {
    if (closed_ || !view_.webViewEnv) {
      return E_ABORT;
    }
    wil::com_ptr<ICoreWebView2WebResourceRequest> request;
    wil::unique_cotaskmem_string uri, method;
    COREWEBVIEW2_WEB_RESOURCE_CONTEXT context;
    wil::com_ptr<ICoreWebView2WebResourceRequestedEventArgs2> details;
    COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS source;
    if (SUCCEEDED(args->QueryInterface(IID_PPV_ARGS(&details))) &&
        SUCCEEDED(details->get_RequestedSourceKind(&source)) && source == COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_DOCUMENT &&
        SUCCEEDED(args->get_ResourceContext(&context)) && SUCCEEDED(args->get_Request(&request)) && request &&
        SUCCEEDED(request->get_Uri(&uri)) && uri && SUCCEEDED(request->get_Method(&method)) && method &&
        policy_.allowRequest(wide_to_utf8(uri.get()), wide_to_utf8(method.get()), context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT)) {
      return S_OK;
    }
    wil::com_ptr<ICoreWebView2WebResourceResponse> denied;
    auto hr = view_.webViewEnv->CreateWebResourceResponse(nullptr, 403, L"Forbidden", L"Cache-Control: no-store", &denied);
    if (SUCCEEDED(hr)) {
      hr = denied ? args->put_Response(denied.get()) : E_FAIL;
    }
    if (FAILED(hr)) {
      fail();
    }
    return hr;
  }

  void StaticDocument::handle(const flutter::MethodCall<flutter::EncodableValue>& call,
    std::unique_ptr<Result> result)
  {
    const auto& method = call.method_name();
    if (method == "closeStaticDocument") {
      result->Success(make_fl_value(close()));
      return;
    }
    if (method == "getTitle" && isCurrent()) {
      result->Success(make_fl_value(view_.getTitle()));
      return;
    }
    const auto args = call.arguments() ? std::get_if<flutter::EncodableMap>(call.arguments()) : nullptr;
    if (!args || closed_ || policy_.revoked()) {
      result->Error("0", "Static document is unavailable.");
      return;
    }
    if (method == "prepareStaticDocument" && !attempted_) {
      attempted_ = true;
      preparing_ = std::move(result);
      prepare(*args);
      return;
    }
    if (ready_ && method == "loadUrl") {
      auto request = get_optional_fl_map_value<flutter::EncodableMap>(*args, "urlRequest");
      if (request && !fl_map_contains_not_null(*request, "body") &&
          policy_.arm(field(*request, "url"), fl_map_contains_not_null(*request, "method") ? field(*request, "method") : "GET")) {
        // Navigate performs a GET. Do not carry caller-controlled headers, bodies or a referrer.
        if (SUCCEEDED(view_.webView->Navigate(utf8_to_wide(policy_.entry()).c_str()))) {
          result->Success(make_fl_value(true));
          return;
        }
        policy_.revoke();
      }
    }
    if (method == "evaluateJavascript" && isCurrent()) {
      auto reply = std::shared_ptr<Result>(std::move(result));
      auto hr = view_.webView->ExecuteScript(utf8_to_wide(field(*args, "source")).c_str(),
        Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
          [weak = weak_from_this(), reply](HRESULT error, LPCWSTR value) -> HRESULT {
            const auto self = weak.lock();
            if (self && self->isCurrent() && SUCCEEDED(error) && value) {
              reply->Success(make_fl_value(wide_to_utf8(value)));
            }
            else {
              reply->Error("0", "Static document evaluation failed.");
            }
            return S_OK;
          }).Get());
      if (FAILED(hr)) {
        reply->Error("0", "Static document evaluation failed.");
      }
      return;
    }
    if (method == "stopLoading") {
      result->Success(make_fl_value(SUCCEEDED(view_.webView->Stop())));
      return;
    }
    result->Error("0", "Operation denied on this static document.");
  }

  void StaticDocument::prepare(const flutter::EncodableMap& args)
  {
    auto env = view_.webViewEnv.try_query<ICoreWebView2Environment7>();
    wil::unique_cotaskmem_string path, version;
    const auto bootstrap = field(args, "bootstrap");
    handler_ = field(args, "handlerName");
    if (!env || FAILED(env->get_UserDataFolder(&path)) || !path || !*path.get() ||
        wide_to_utf8(path.get()) != field(args, "userDataFolder") ||
        FAILED(env->get_BrowserVersionString(&version)) || !version || !*version.get() ||
        handler_.empty() || bootstrap.empty() || bootstrap.find('\0') != std::string::npos ||
        !policy_.prepare(field(args, "origin"), field(args, "entryUrl"))) {
      finishPreparation(false);
      return;
    }
    version_ = wide_to_utf8(version.get());

    // The bundle server also forbids frames, workers and connections via CSP. File
    // inputs need native chooser interception even when script picker APIs are hidden.
    auto source = R"JS((() => {
      'use strict';
      try {
        const deny = (object, names) => {
          for (const name of names) {
            Object.defineProperty(object, name, {value: undefined, writable: false, configurable: false});
          }
        };
        deny(window, ['RTCPeerConnection', 'webkitRTCPeerConnection', 'mozRTCPeerConnection',
          'RTCTransport', 'RTCIceTransport', 'WebTransport', 'WebSocket', 'WebSocketStream',
          'showOpenFilePicker', 'showDirectoryPicker', 'showSaveFilePicker', 'print']);
        deny(Navigator.prototype, ['clipboard', 'mediaDevices', 'getUserMedia', 'webkitGetUserMedia',
          'mozGetUserMedia', 'sendBeacon', 'serviceWorker', 'share']);
        deny(navigator, ['clipboard']);
        deny(Document.prototype, ['execCommand']);
        for (const type of ['copy', 'cut', 'paste']) {
          window.addEventListener(type, event => {
            event.stopImmediatePropagation();
            event.preventDefault();
          }, true);
        }
      } catch (_) {
        // A partially installed guard must never expose the bootstrap.
        window.stop();
        return;
      }
      if (window !== window.top || location.href !== )JS" + json(policy_.entry()).dump() + R"JS() return;
      const handler = )JS" + json(handler_).dump() + R"JS(;
      const webview = window.chrome.webview;
      const pending = new Map();
      let nextId = 0;
      webview.addEventListener('message', ({data}) => {
        const item = pending.get(data.id);
        if (!item) return;
        pending.delete(data.id);
        if (data.ok) item.resolve(data.result);
        else item.reject(new Error('Host call failed.'));
      });
      const callHandler = (name, message) => new Promise((resolve, reject) => {
        if (name !== handler) throw new Error('Unknown handler.');
        const id = ++nextId;
        pending.set(id, {resolve, reject});
        try { webview.postMessage({id, name, message}); }
        catch (error) { pending.delete(id); reject(error); }
      });
      Object.defineProperty(window, 'flutter_inappwebview', {value: Object.freeze({callHandler})});
    )JS" + bootstrap + "\n})();";

    auto hr = view_.webView->CallDevToolsProtocolMethod(L"Page.setInterceptFileChooserDialog",
      LR"({"enabled":true,"cancel":true})", Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
        [weak = weak_from_this(), source = std::move(source)](HRESULT error, LPCWSTR) -> HRESULT {
          auto self = weak.lock();
          if (!self || !self->preparing_) {
            return S_OK;
          }
          if (FAILED(error) || self->policy_.revoked() ||
              FAILED(self->view_.webView->AddScriptToExecuteOnDocumentCreated(utf8_to_wide(source).c_str(),
                Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(
                  [weak](HRESULT status, LPCWSTR id) -> HRESULT {
                    if (auto document = weak.lock()) {
                      document->finishPreparation(SUCCEEDED(status) && id && *id);
                    }
                    return S_OK;
                  }).Get()))) {
            self->finishPreparation(false);
          }
          return S_OK;
        }).Get());
    if (FAILED(hr)) {
      finishPreparation(false);
    }
  }

  void StaticDocument::finishPreparation(bool success)
  {
    auto result = std::move(preparing_);
    if (!result) {
      return;
    }
    if (!success || policy_.revoked()) {
      policy_.revoke();
      result->Error("0", "Static document preparation failed.");
      return;
    }
    ready_ = true;
    auto response = report(version_);
    response.emplace(flutter::EncodableValue("entryUrl"), flutter::EncodableValue(policy_.entry()));
    result->Success(flutter::EncodableValue(response));
  }

  bool StaticDocument::isCurrent() const
  {
    return !closed_ && view_.channelDelegate && policy_.acceptsMessage(policy_.entry(), currentUrl(view_.webView.get()));
  }

  HRESULT StaticDocument::message(ICoreWebView2WebMessageReceivedEventArgs* args)
  {
    wil::unique_cotaskmem_string source, payload;
    if (closed_ || !view_.channelDelegate || FAILED(args->get_Source(&source)) || !source ||
        !policy_.acceptsMessage(wide_to_utf8(source.get()), currentUrl(view_.webView.get())) ||
        FAILED(args->get_WebMessageAsJson(&payload)) || !payload) {
      return S_OK;
    }
    auto call = json::parse(wide_to_utf8(payload.get()), nullptr, false);
    if (!call.is_object() || !call.contains("name") || call["name"] != handler_ ||
        !call.contains("id") || !call["id"].is_number_unsigned() ||
        !call.contains("message") || !call["message"].is_object()) {
      return S_OK;
    }

    auto callback = std::make_unique<WebViewChannelDelegate::CallJsHandlerCallback>();
    auto respond = [weak = weak_from_this(), id = call["id"]](const flutter::EncodableValue* value) {
      auto self = weak.lock();
      if (!self || !self->isCurrent()) {
        return;
      }
      const auto encoded = value ? std::get_if<std::string>(value) : nullptr;
      const bool valid = encoded && json::accept(*encoded);
      const auto reply = "{\"id\":" + id.dump() + (valid ? ",\"ok\":true,\"result\":" + *encoded : ",\"ok\":false") + "}";
      if (FAILED(self->view_.webView->PostWebMessageAsJson(utf8_to_wide(reply).c_str()))) {
        self->fail();
      }
    };
    callback->defaultBehaviour = [respond](const std::optional<const flutter::EncodableValue*> value) {
      respond(value.value_or(nullptr));
    };
    callback->error = [respond](const std::string&, const std::string&, const flutter::EncodableValue*) {
      respond(nullptr);
    };
    auto data = std::make_unique<JavaScriptHandlerFunctionData>(
      policy_.origin(), wide_to_utf8(source.get()), true, "[" + call["message"].dump() + "]");
    view_.channelDelegate->onCallJsHandler(handler_, std::move(data), std::move(callback));
    return S_OK;
  }

  void StaticDocument::fail()
  {
    policy_.revoke();
    finishPreparation(false);
    if (closed_ || !view_.webView) {
      return;
    }
    view_.webView->Stop();
    if (view_.channelDelegate) {
      auto request = std::make_shared<WebResourceRequest>(policy_.entry(), "GET", std::nullopt, true);
      auto error = std::make_shared<WebResourceError>("Static document unavailable.", COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED);
      view_.channelDelegate->onReceivedError(std::move(request), std::move(error));
    }
  }

  bool StaticDocument::close()
  {
    if (closed_) {
      return true;
    }
    policy_.revoke();
    finishPreparation(false);
    HWND hwnd = nullptr;
    if (!view_.webViewController) {
      return false;
    }
    const auto windowResult = view_.webViewController->get_ParentWindow(&hwnd);
    if (FAILED(view_.webViewController->Close())) {
      return false;
    }
    closed_ = true;
    view_.webView = nullptr;
    view_.webViewController = nullptr;
    view_.webViewCompositionController = nullptr;
    view_.webViewEnv = nullptr;
    return SUCCEEDED(windowResult) && (!hwnd || DestroyWindow(hwnd));
  }
}
