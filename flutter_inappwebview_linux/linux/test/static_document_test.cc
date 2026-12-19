#include "static_document.h"

#include <libsoup/soup.h>
#include <wpe/headless/wpe-headless.h>
#include <wpe/wpe-platform.h>

#include <cstring>
#include <string>
#include <utility>

#include "protocol.h"

namespace {
using flutter_inappwebview_plugin::static_document::StaticDocument;
using flutter_inappwebview_plugin::static_document::ValidEntry;

// Exercise the production WebKit process extension and the UI process together.
// Both servers are local so a denied request can be detected without Internet access.
struct Site {
  std::string script;
  unsigned unexpected = 0;
};

void Serve(SoupServer*, SoupServerMessage* message, const char* path, GHashTable*, gpointer data) {
  auto& site = *static_cast<Site*>(data);
  const auto respond = [message](const char* mime, const char* body) {
    soup_server_message_set_status(message, SOUP_STATUS_OK, nullptr);
    soup_server_message_set_response(message, mime, SOUP_MEMORY_COPY, body, std::strlen(body));
  };
  if (!std::strcmp(path, "/index.html")) {
    respond("text/html", R"HTML(<!doctype html><script type="module" src="main.mjs"></script>)HTML");
  } else if (!std::strcmp(path, "/main.mjs")) {
    respond("text/javascript", site.script.c_str());
  } else if (!std::strcmp(path, "/redirect")) {
    soup_server_message_set_redirect(message, SOUP_STATUS_FOUND, "/index.html");
  } else if (!std::strcmp(path, "/file")) {
    respond("application/octet-stream", "download");
  } else {
    ++site.unexpected;
    respond("text/html", "unexpected");
  }
}

std::string Listen(SoupServer* server, Site& site) {
  soup_server_add_handler(server, nullptr, Serve, &site, nullptr);
  g_assert_true(soup_server_listen_local(server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, nullptr));
  GSList* uris = soup_server_get_uris(server);
  auto port = g_uri_get_port(static_cast<GUri*>(uris->data));
  g_slist_free_full(uris, reinterpret_cast<GDestroyNotify>(g_uri_unref));
  return "http://127.0.0.1:" + std::to_string(port);
}

enum class Expected { kSuccess, kInvalidated, kRevoked, kClosedDuringPrepare };

void Exercise(WPEDisplay* display, const std::string& origin, const std::string& path,
              Expected expected) {
  const auto entry = origin + path;
  g_autoptr(GMainLoop) loop = g_main_loop_new(nullptr, FALSE);
  g_autoptr(WebKitWebContext) context = StaticDocument::CreateContext();
  g_autoptr(WebKitNetworkSession) session = webkit_network_session_new_ephemeral();
  g_autoptr(WebKitWebView) view = WEBKIT_WEB_VIEW(g_object_new(
      WEBKIT_TYPE_WEB_VIEW, "display", display, "web-context", context, "network-session", session,
      nullptr));
  if (expected == Expected::kClosedDuringPrepare) {
    // There may be no running process yet. Closing must still finish the call
    // without relying on a termination notification or a later event-loop turn.
    unsigned completions = 0;
    auto document = std::make_shared<StaticDocument>(view, StaticDocument::Dispatch{}, [] {
      g_error("intentional close reported an invalidation");
    });
    document->Prepare(origin, entry, "testHandler", "void 0", [&](bool ready) {
      ++completions;
      g_assert_false(ready);
    });
    document->Close();
    document->Close();
    document.reset();
    g_assert_cmpuint(completions, ==, 1);
    return;
  }
  auto* settings = webkit_web_view_get_settings(view);
  webkit_settings_set_javascript_can_open_windows_automatically(settings, TRUE);
  g_signal_connect(view, "notify::title", G_CALLBACK(+[](WebKitWebView* source, GParamSpec*,
                                                        gpointer data) {
    const auto* title = webkit_web_view_get_title(source);
    if (title && *title) g_main_loop_quit(static_cast<GMainLoop*>(data));
  }), loop);
  struct Termination {
    GMainLoop* loop;
    bool closed = false;
  } termination{loop};
  g_signal_connect(view, "web-process-terminated", G_CALLBACK(
      +[](WebKitWebView*, WebKitWebProcessTerminationReason reason, Termination* result) {
        g_assert_cmpint(reason, ==, WEBKIT_WEB_PROCESS_TERMINATED_BY_API);
        result->closed = true;
        g_main_loop_quit(result->loop);
      }), &termination);
  unsigned calls = 0;
  bool invalidated = false;
  std::shared_ptr<StaticDocument> document;
  document = std::make_shared<StaticDocument>(view,
      [&](const std::string& name, const std::string& sender, const std::string& url,
          const std::string& args, StaticDocument::Reply reply) {
        g_assert_cmpstr(name.c_str(), ==, "testHandler");
        g_assert_cmpstr(sender.c_str(), ==, origin.c_str());
        g_assert_cmpstr(url.c_str(), ==, entry.c_str());
        g_assert_cmpstr(args.c_str(), ==, R"JSON([{"kind":"hello"}])JSON");
        ++calls;
        if (expected == Expected::kRevoked) document->Close();
        reply(R"JSON({"result":"accepted"})JSON");
      }, [&] {
        invalidated = true;
        g_main_loop_quit(loop);
      });
  g_signal_connect(view, "create", G_CALLBACK(+[](WebKitWebView*, WebKitNavigationAction*,
                                                gpointer) -> WebKitWebView* {
    g_error("a new window escaped the policy");
  }), nullptr);
  document->Prepare(origin, entry, "testHandler", "window.bootstrapInstalled = true;",
                    [&](bool ready) {
    g_assert_true(ready);
    document->Prepare(origin, entry, "second", "void 0", [](bool ok) { g_assert_false(ok); });
    webkit_web_view_load_uri(view, entry.c_str());
  });
  auto timeout = g_timeout_add_seconds(15, +[](gpointer) -> gboolean {
    g_error("static document test timed out");
  }, nullptr);
  g_main_loop_run(loop);
  g_source_remove(timeout);
  g_assert_cmpint(invalidated, ==, (expected == Expected::kInvalidated));
  if (expected == Expected::kInvalidated) {
    g_assert_cmpuint(calls, ==, 0);
  } else {
    g_assert_cmpuint(calls, ==, 1);
    if (expected == Expected::kRevoked) {
      g_assert_true(termination.closed);
    } else {
      g_assert_cmpstr(webkit_web_view_get_title(view), ==, "accepted");
    }
  }
  document->Close();
  g_signal_handlers_disconnect_by_data(view, &termination);
  g_signal_handlers_disconnect_by_data(view, loop);
}

}  // namespace

int main() {
  g_assert_true(StaticDocument::Available());
  g_autoptr(WPEDisplay) display = wpe_display_headless_new();
  g_assert_true(wpe_display_connect(display, nullptr));
  Site site;
  Site other;
  g_autoptr(SoupServer) server = soup_server_new(nullptr, nullptr);
  g_autoptr(SoupServer) unrelated = soup_server_new(nullptr, nullptr);
  const auto origin = Listen(server, site);
  const auto second = Listen(unrelated, other);
  for (const auto* path : {"/", "//index.html", "/../other.html", "/%61", "/a#frag", "/a?b",
                           "/a\\b", ".example.com/a", "@example.com/a"}) {
    g_assert_false(ValidEntry(origin, origin + path));
  }
  g_assert_false(ValidEntry(origin, second + "/index.html"));

  Exercise(display, origin, "/index.html", Expected::kClosedDuringPrepare);
  site.script = "const other = '" + second + "';" + R"JS(
    (async () => {
      if (!window.bootstrapInstalled || document.cookie || localStorage.getItem('test'))
        throw Error('shared storage or missing bootstrap');
      document.cookie = 'onlyHere=1';
      localStorage.setItem('test', '1');
      if (!document.cookie || localStorage.getItem('test') !== '1') throw Error('storage setup');
      if (window.open('/popup')) throw Error('popup opened');
      const image = new Image();
      await new Promise((resolve, reject) => {
        image.onload = () => reject(Error('foreign request'));
        image.onerror = resolve;
        image.src = other + '/foreign';
      });
      const bridge = window.flutter_inappwebview;
      bridge.callHandler('differentHandler', {kind: 'unexpected'});
      const reply = await bridge.callHandler('testHandler', {kind: 'hello'});
      document.title = reply.result;
    })().catch(error => { document.title = String(error); });
  )JS";
  Exercise(display, origin, "/index.html", Expected::kSuccess);
  Exercise(display, origin, "/index.html", Expected::kSuccess);
  g_assert_cmpuint(other.unexpected, ==, 0);
  site.script = R"JS(
    window.flutter_inappwebview.callHandler('testHandler', {kind: 'hello'}).then(
      () => { document.title = 'leaked'; },
      () => { document.title = 'rejected'; });
  )JS";
  Exercise(display, origin, "/index.html", Expected::kRevoked);
  site.script = R"JS(
    const frame = document.createElement('iframe');
    frame.src = '/subframe.html';
    document.body.appendChild(frame);
  )JS";
  Exercise(display, origin, "/index.html", Expected::kInvalidated);
  site.script = "location.href = '/replacement.html';";
  Exercise(display, origin, "/index.html", Expected::kInvalidated);
  Exercise(display, origin, "/redirect", Expected::kInvalidated);
  Exercise(display, origin, "/file", Expected::kInvalidated);
  g_assert_cmpuint(site.unexpected, ==, 0);
  g_print("Static document checks passed\n");
  return 0;
}
