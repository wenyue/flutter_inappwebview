#include "static_document.h"

#include <cstring>
#include <utility>

#include "protocol.h"

namespace flutter_inappwebview_plugin::static_document {
namespace {

std::string ExtensionDirectory() {
  g_autofree gchar* exe = g_file_read_link("/proc/self/exe", nullptr);
  if (!exe) return {};
  g_autofree gchar* dirname = g_path_get_dirname(exe);
  return std::string(dirname) + "/lib/flutter_inappwebview_static_document";
}

void Reject(WebKitUserMessage* message) {
  webkit_user_message_send_reply(message, webkit_user_message_new(kRejected, nullptr));
}

}  // namespace

bool StaticDocument::Available() {
#ifdef HAVE_WPE_STATIC_DOCUMENT
  const auto dir = ExtensionDirectory();
  return !dir.empty() && webkit_get_major_version() == 2 && webkit_get_minor_version() >= 50 &&
         g_file_test((dir + "/libstatic_document.so").c_str(), G_FILE_TEST_IS_REGULAR);
#else
  return false;
#endif
}

WebKitWebContext* StaticDocument::CreateContext() {
  if (!Available()) return nullptr;
  auto* context = webkit_web_context_new();
  if (!context) return nullptr;
  const auto dir = ExtensionDirectory();
  webkit_web_context_set_web_process_extensions_directory(context, dir.c_str());
  webkit_web_context_add_path_to_sandbox(context, dir.c_str(), TRUE);
  return context;
}

StaticDocument::StaticDocument(WebKitWebView* view, Dispatch dispatch,
                               std::function<void()> invalidated)
    : view_(view), dispatch_(std::move(dispatch)), invalidated_(std::move(invalidated)) {
  g_signal_connect(view_, "decide-policy", G_CALLBACK(OnPolicy), this);
  g_signal_connect(view_, "user-message-received", G_CALLBACK(OnMessage), this);
  g_signal_connect(view_, "load-changed", G_CALLBACK(OnLoad), this);
  g_signal_connect(view_, "notify::uri", G_CALLBACK(OnUri), this);
  g_signal_connect(view_, "create", G_CALLBACK(+[](WebKitWebView* view, WebKitNavigationAction*,
                                                  gpointer) -> WebKitWebView* {
    g_signal_stop_emission_by_name(view, "create");
    return nullptr;
  }), this);
  g_signal_connect(view_, "permission-request", G_CALLBACK(
      +[](WebKitWebView*, WebKitPermissionRequest* request, gpointer) -> gboolean {
        webkit_permission_request_deny(request);
        return TRUE;
      }), this);
  g_signal_connect(view_, "run-file-chooser", G_CALLBACK(
      +[](WebKitWebView*, WebKitFileChooserRequest* request, gpointer) -> gboolean {
        webkit_file_chooser_request_cancel(request);
        return TRUE;
      }), this);
  g_signal_connect(view_, "authenticate", G_CALLBACK(
      +[](WebKitWebView*, WebKitAuthenticationRequest* request, gpointer) -> gboolean {
        webkit_authentication_request_cancel(request);
        return TRUE;
      }), this);
  g_signal_connect(view_, "script-dialog", G_CALLBACK(
      +[](WebKitWebView*, WebKitScriptDialog*, gpointer) -> gboolean { return TRUE; }), this);
  g_signal_connect(view_, "web-process-terminated", G_CALLBACK(
      +[](WebKitWebView*, WebKitWebProcessTerminationReason, StaticDocument* self) {
        self->FinishClose(false);
      }), this);
  g_signal_connect(webkit_web_view_get_network_session(view_), "download-started",
                   G_CALLBACK(+[](WebKitNetworkSession*, WebKitDownload* download, gpointer) {
                     webkit_download_cancel(download);
                   }), this);
}

StaticDocument::~StaticDocument() {
  Close();
  g_signal_handlers_disconnect_by_data(view_, this);
  g_signal_handlers_disconnect_by_data(webkit_web_view_get_network_session(view_), this);
}

void StaticDocument::Prepare(const std::string& origin, const std::string& entry,
                             const std::string& handler, const std::string& bootstrap,
                             std::function<void(bool)> complete) {
  if (state_ != State::kNew || !ValidEntry(origin, entry) || handler.empty() || bootstrap.empty() ||
      !webkit_network_session_is_ephemeral(webkit_web_view_get_network_session(view_)) ||
      webkit_web_view_get_uri(view_)) {
    complete(false);
    return;
  }
  origin_ = origin;
  entry_ = entry;
  handler_ = handler;
  state_ = State::kProbing;
  prepared_ = std::move(complete);
  using Probe = std::weak_ptr<StaticDocument>;
  auto* args = g_variant_new("(ssss)", origin.c_str(), entry.c_str(), handler.c_str(),
                             bootstrap.c_str());
  // Presence of the shared object alone does not prove that the sandbox loaded it.
  webkit_web_view_send_message_to_page(
      view_, webkit_user_message_new(kPrepare, args), nullptr,
      [](GObject* source, GAsyncResult* result, gpointer data) {
        std::unique_ptr<Probe> probe(static_cast<Probe*>(data));
        auto* view = WEBKIT_WEB_VIEW(source);
        g_autoptr(WebKitUserMessage) reply =
            webkit_web_view_send_message_to_page_finish(view, result, nullptr);
        GVariant* value = reply ? webkit_user_message_get_parameters(reply) : nullptr;
        auto self = probe->lock();
        if (!self || self->state_ != State::kProbing) return;
        if (reply &&
            !g_strcmp0(webkit_user_message_get_name(reply), kReady) && value &&
            g_variant_is_of_type(value, G_VARIANT_TYPE_UINT64) &&
            g_variant_get_uint64(value) == webkit_web_view_get_page_id(view)) {
          self->page_ = g_variant_get_uint64(value);
          self->state_ = State::kArmed;
          std::exchange(self->prepared_, {})(true);
        } else {
          self->Close();
        }
      }, new Probe(weak_from_this()));
}

void StaticDocument::Close() {
  FinishClose(true);
}

void StaticDocument::FinishClose(bool terminate_process) {
  if (state_ == State::kClosed) return;
  state_ = State::kClosed;
  // Stopping a load leaves scripts and timers running. This view has its own
  // context and ephemeral session, so terminating its process is private to it.
  if (terminate_process) {
    webkit_web_view_stop_loading(view_);
    webkit_web_view_terminate_web_process(view_);
  }
  // The Flutter method call must finish even if the page never answers the probe.
  if (prepared_) std::exchange(prepared_, {})(false);
}

bool StaticDocument::IsCurrent() const {
  return state_ == State::kActive && page_ == webkit_web_view_get_page_id(view_) &&
         !g_strcmp0(webkit_web_view_get_uri(view_), entry_.c_str());
}

void StaticDocument::Invalidate() {
  if (state_ == State::kClosed) return;
  Close();
  invalidated_();
}

gboolean StaticDocument::OnPolicy(WebKitWebView*, WebKitPolicyDecision* decision,
                                  WebKitPolicyDecisionType type, StaticDocument* self) {
  if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION && self->state_ == State::kArmed) {
    auto* action = webkit_navigation_policy_decision_get_navigation_action(
        WEBKIT_NAVIGATION_POLICY_DECISION(decision));
    auto* request = webkit_navigation_action_get_request(action);
    if (!webkit_navigation_action_is_redirect(action) &&
        !g_strcmp0(webkit_uri_request_get_http_method(request), "GET") &&
        !g_strcmp0(webkit_uri_request_get_uri(request), self->entry_.c_str())) {
      self->state_ = State::kRequested;
      webkit_policy_decision_use(decision);
      return TRUE;
    }
  } else if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE && self->state_ == State::kRequested) {
    auto* policy = WEBKIT_RESPONSE_POLICY_DECISION(decision);
    auto* response = webkit_response_policy_decision_get_response(policy);
    if (webkit_response_policy_decision_is_main_frame_main_resource(policy) &&
        webkit_response_policy_decision_is_mime_type_supported(policy) &&
        webkit_uri_response_get_status_code(response) == 200 &&
        !g_strcmp0(webkit_uri_response_get_mime_type(response), "text/html") &&
        !g_strcmp0(webkit_uri_response_get_uri(response), self->entry_.c_str())) {
      self->state_ = State::kResponse;
      webkit_policy_decision_use(decision);
      return TRUE;
    }
  }
  webkit_policy_decision_ignore(decision);
  if (type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) self->Invalidate();
  return TRUE;
}

void StaticDocument::OnLoad(WebKitWebView* view, WebKitLoadEvent event, StaticDocument* self) {
  if (event == WEBKIT_LOAD_COMMITTED) {
    if (self->state_ == State::kResponse && self->page_ == webkit_web_view_get_page_id(view) &&
        !g_strcmp0(webkit_web_view_get_uri(view), self->entry_.c_str())) {
      self->state_ = State::kActive;
    } else {
      self->Invalidate();
    }
  } else if (event == WEBKIT_LOAD_REDIRECTED ||
             (event == WEBKIT_LOAD_STARTED && self->state_ == State::kActive)) {
    self->Invalidate();
  }
}

void StaticDocument::OnUri(WebKitWebView*, GParamSpec*, StaticDocument* self) {
  if (self->state_ == State::kActive && !self->IsCurrent()) self->Invalidate();
}

gboolean StaticDocument::OnMessage(WebKitWebView*, WebKitUserMessage* message,
                                   StaticDocument* self) {
  auto* value = webkit_user_message_get_parameters(message);
  if (g_strcmp0(webkit_user_message_get_name(message), kCall) || !value ||
      !g_variant_is_of_type(value, G_VARIANT_TYPE("(ttss)")) || !self->IsCurrent()) {
    Reject(message);
    return TRUE;
  }
  guint64 page, frame;
  const char *url, *json;
  g_variant_get(value, "(tt&s&s)", &page, &frame, &url, &json);
  if (page != self->page_ || frame == 0 || (self->frame_ && self->frame_ != frame) ||
      self->entry_ != url || std::strlen(json) > kMaxMessageBytes) {
    Reject(message);
    return TRUE;
  }
  self->frame_ = frame;
  auto pending = std::shared_ptr<WebKitUserMessage>(WEBKIT_USER_MESSAGE(g_object_ref(message)),
                                                   g_object_unref);
  self->dispatch_(self->handler_, self->origin_, self->entry_, std::string("[") + json + "]",
      [weak = self->weak_from_this(), pending](std::optional<std::string> response) {
        auto current = weak.lock();
        if (!current || !current->IsCurrent() || !response) {
          Reject(pending.get());
          return;
        }
        webkit_user_message_send_reply(pending.get(), webkit_user_message_new(
            kReply, g_variant_new_string(response->c_str())));
      });
  return TRUE;
}

}  // namespace flutter_inappwebview_plugin::static_document
