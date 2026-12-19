#include "protocol.h"

#include <wpe/webkit-web-process-extension.h>

#include <cstring>
#include <memory>

namespace flutter_inappwebview_plugin::static_document {
namespace {

struct PagePolicy {
  std::string origin;
  std::string entry;
  std::string handler;
  std::string bootstrap;
  bool injected = false;
};

constexpr char kPolicyKey[] = "static-document-policy";

struct Binding {
  Binding(WebKitWebPage* owner, WebKitFrame* sender) {
    g_weak_ref_init(&page, owner);
    g_weak_ref_init(&frame, sender);
  }

  ~Binding() {
    g_weak_ref_clear(&frame);
    g_weak_ref_clear(&page);
  }

  GWeakRef page;
  GWeakRef frame;
};

struct Promise {
  JSCValue* resolve;
  JSCValue* reject;

  ~Promise() {
    g_object_unref(resolve);
    g_object_unref(reject);
  }
};

void OnReply(GObject* source, GAsyncResult* result, gpointer data) {
  std::unique_ptr<Promise> promise(static_cast<Promise*>(data));
  g_autoptr(WebKitUserMessage) reply =
      webkit_web_page_send_message_to_view_finish(WEBKIT_WEB_PAGE(source), result, nullptr);
  GVariant* value = reply ? webkit_user_message_get_parameters(reply) : nullptr;
  JSCContext* context = jsc_value_get_context(promise->resolve);
  g_autoptr(JSCValue) response = nullptr;
  if (reply && !g_strcmp0(webkit_user_message_get_name(reply), kReply) && value &&
      g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
    response = jsc_value_new_from_json(context, g_variant_get_string(value, nullptr));
  }
  // The resolvers belong to the originating page's realm, never a replacement.
  g_autoptr(JSCValue) ignored = response
      ? jsc_value_function_call(promise->resolve, JSC_TYPE_VALUE, response, G_TYPE_NONE)
      : jsc_value_function_call(promise->reject, G_TYPE_STRING, "Document unavailable", G_TYPE_NONE);
}

struct Call {
  WebKitWebPage* page;
  WebKitUserMessage* message;
};

void Send(JSCValue* resolve, JSCValue* reject, gpointer data) {
  auto* call = static_cast<Call*>(data);
  auto* promise = new Promise{JSC_VALUE(g_object_ref(resolve)), JSC_VALUE(g_object_ref(reject))};
  webkit_web_page_send_message_to_view(call->page, call->message, nullptr, OnReply, promise);
}

JSCValue* CallHandler(const char* name, JSCValue* argument, Binding* binding) {
  auto* context = jsc_context_get_current();
  g_autoptr(WebKitFrame) frame = WEBKIT_FRAME(g_weak_ref_get(&binding->frame));
  g_autoptr(WebKitWebPage) page = WEBKIT_WEB_PAGE(g_weak_ref_get(&binding->page));
  if (!page || !frame || !webkit_frame_is_main_frame(frame)) return jsc_value_new_undefined(context);
  auto* policy = static_cast<PagePolicy*>(g_object_get_data(G_OBJECT(page), kPolicyKey));
  g_autoptr(JSCContext) sender = webkit_frame_get_js_context(frame);
  if (!policy || sender != context || !name || policy->handler != name || !argument ||
      !jsc_value_is_object(argument))
    return jsc_value_new_undefined(context);

  // Serialization may call user code. Recheck the current frame after it finishes.
  g_autofree char* json = jsc_value_to_json(argument, 0);
  if (!json || std::strlen(json) > kMaxMessageBytes ||
      g_strcmp0(webkit_frame_get_uri(frame), policy->entry.c_str()) ||
      g_strcmp0(webkit_web_page_get_uri(page), policy->entry.c_str()))
    return jsc_value_new_undefined(context);

  auto* parameters = g_variant_new("(ttss)", webkit_web_page_get_id(page),
                                   webkit_frame_get_id(frame), webkit_frame_get_uri(frame), json);
  Call call{page, webkit_user_message_new(kCall, parameters)};
  return jsc_value_new_promise(context, Send, &call);
}

void OnWindowCleared(WebKitScriptWorld*, WebKitWebPage* page, WebKitFrame* frame, gpointer) {
  auto* policy = static_cast<PagePolicy*>(g_object_get_data(G_OBJECT(page), kPolicyKey));
  if (!policy || policy->entry.empty() || policy->injected || !webkit_frame_is_main_frame(frame) ||
      g_strcmp0(webkit_frame_get_uri(frame), policy->entry.c_str())) return;
  policy->injected = true;
  g_autoptr(JSCContext) context = webkit_frame_get_js_context(frame);
  g_autoptr(JSCValue) bridge = jsc_value_new_object(context, nullptr, nullptr);
  g_autoptr(JSCValue) handler = jsc_value_new_function(
      context, "callHandler", G_CALLBACK(CallHandler), new Binding(page, frame),
      [](gpointer data) { delete static_cast<Binding*>(data); },
      JSC_TYPE_VALUE, 2, G_TYPE_STRING, JSC_TYPE_VALUE);
  jsc_value_object_set_property(bridge, "callHandler", handler);
  jsc_context_set_value(context, "flutter_inappwebview", bridge);
  g_autoptr(JSCValue) ignored = jsc_context_evaluate(context, policy->bootstrap.c_str(), -1);
}

gboolean OnRequest(WebKitWebPage*, WebKitURIRequest* request, WebKitURIResponse* redirect,
                   PagePolicy* policy) {
  const auto* uri = webkit_uri_request_get_uri(request);
  return redirect || !uri || policy->origin.empty() ||
         g_strcmp0(webkit_uri_request_get_http_method(request), "GET") ||
         !ValidEntry(policy->origin, uri);
}

gboolean OnPrepare(WebKitWebPage* page, WebKitUserMessage* message, PagePolicy* policy) {
  auto* args = webkit_user_message_get_parameters(message);
  if (g_strcmp0(webkit_user_message_get_name(message), kPrepare) || !policy->entry.empty() ||
      !args || !g_variant_is_of_type(args, G_VARIANT_TYPE("(ssss)"))) return FALSE;
  const char *origin, *entry, *handler, *bootstrap;
  g_variant_get(args, "(&s&s&s&s)", &origin, &entry, &handler, &bootstrap);
  if (!ValidEntry(origin, entry) || !*handler || !*bootstrap) return FALSE;
  policy->origin = origin;
  policy->entry = entry;
  policy->handler = handler;
  policy->bootstrap = bootstrap;
  webkit_user_message_send_reply(message, webkit_user_message_new(
      kReady, g_variant_new_uint64(webkit_web_page_get_id(page))));
  return TRUE;
}

void OnPageCreated(WebKitWebProcessExtension*, WebKitWebPage* page, gpointer) {
  auto* policy = new PagePolicy();
  g_object_set_data_full(G_OBJECT(page), kPolicyKey, policy,
                         [](gpointer data) { delete static_cast<PagePolicy*>(data); });
  g_signal_connect(page, "send-request", G_CALLBACK(OnRequest), policy);
  g_signal_connect(page, "user-message-received", G_CALLBACK(OnPrepare), policy);
}

}  // namespace
}  // namespace flutter_inappwebview_plugin::static_document

extern "C" G_MODULE_EXPORT void webkit_web_process_extension_initialize(
    WebKitWebProcessExtension* extension) {
  using namespace flutter_inappwebview_plugin::static_document;
  g_signal_connect(extension, "page-created", G_CALLBACK(OnPageCreated), nullptr);
  g_signal_connect(webkit_script_world_get_default(), "window-object-cleared",
                   G_CALLBACK(OnWindowCleared), nullptr);
}
