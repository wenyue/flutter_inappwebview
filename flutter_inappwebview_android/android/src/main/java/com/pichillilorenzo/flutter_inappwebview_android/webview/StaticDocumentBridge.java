package com.pichillilorenzo.flutter_inappwebview_android.webview;

import android.net.Uri;
import android.util.JsonReader;
import android.util.JsonToken;
import android.webkit.WebView;

import androidx.webkit.JavaScriptReplyProxy;
import androidx.webkit.WebMessageCompat;
import androidx.webkit.WebViewCompat;

import com.pichillilorenzo.flutter_inappwebview_android.types.JavaScriptHandlerFunctionData;

import org.json.JSONObject;

import java.io.IOException;
import java.io.StringReader;
import java.util.Collections;
import java.util.HashMap;
import java.util.Map;

import io.flutter.plugin.common.MethodChannel;

/** The native reply proxy identifies a single injected object, including across async replies. */
final class StaticDocumentBridge implements WebViewCompat.WebMessageListener {
  private final WebView view;
  private final MethodChannel channel;
  private final StaticDocumentSession session;
  private final Runnable invalidate;
  private JavaScriptReplyProxy sender;

  StaticDocumentBridge(WebView view, MethodChannel channel, StaticDocumentSession session, Runnable invalidate) {
    this.invalidate = invalidate;
    this.view = view;
    this.channel = channel;
    this.session = session;
  }

  void install(String bootstrap) {
    WebViewCompat.addWebMessageListener(view, "__staticDocument", Collections.singleton(session.origin), this);
    // The network load switch and connect-src do not disable WebRTC. Install a denial-only
    // script in every frame, including inherited blank documents, before the origin-bound API.
    WebViewCompat.addDocumentStartJavaScript(view, OFFLINE_SCRIPT, Collections.singleton("*"));
    WebViewCompat.addDocumentStartJavaScript(view, script(session.entry, session.handler, bootstrap),
        Collections.singleton(session.origin));
  }

  static final String OFFLINE_SCRIPT = """
      (() => {
        try {
          const deny = (object, names) => {
            for (const name of names) {
              Object.defineProperty(object, name, {
                value: undefined, writable: false, configurable: false
              });
            }
          };
          deny(window, ['RTCPeerConnection', 'webkitRTCPeerConnection', 'mozRTCPeerConnection',
                        'RTCTransport', 'RTCIceTransport', 'WebTransport', 'WebSocket', 'WebSocketStream']);
          deny(Navigator.prototype, ['clipboard', 'mediaDevices', 'getUserMedia', 'webkitGetUserMedia',
                                     'mozGetUserMedia', 'sendBeacon', 'serviceWorker', 'share']);
          deny(Document.prototype, ['execCommand']);
          for (const type of ['copy', 'cut', 'paste']) {
            window.addEventListener(type, event => {
              event.stopImmediatePropagation();
              event.preventDefault();
            }, true);
          }
          Object.defineProperty(window, '__staticDocumentOffline', {value: true});
        } catch (_) {
          window.stop();
        }
      })();
      """;

  static String script(String entry, String handler, String bootstrap) {
    // The bootstrap must run before page scripts. Hold calls until the native commit callback,
    // which can arrive on either side of the first message from the document.
    return String.format(java.util.Locale.ROOT, """
        (() => {
          if (window !== window.top || location.href !== %s) return;
          const port = window.__staticDocument;
          if (window.__staticDocumentOffline !== true) {
            port.postMessage('unavailable');
            return;
          }
          const pending = new Map();
          let next = 0, ready;
          const committed = new Promise(resolve => { ready = resolve; });
          port.onmessage = event => {
            if (event.data === 'ready') return ready();
            const [id, ok, value] = JSON.parse(event.data);
            const call = pending.get(id);
            if (!call) return;
            pending.delete(id);
            if (ok) call.resolve(value);
            else call.reject(new Error('Static document request failed'));
          };
          window.flutter_inappwebview = {
            async callHandler(name, message) {
              if (name !== %s) throw new Error('Unknown handler');
              if (!message || typeof message !== 'object' || Array.isArray(message)) {
                throw new TypeError('Expected one message object');
              }
              const data = JSON.stringify(message);
              await committed;
              return new Promise((resolve, reject) => {
                const id = ++next;
                pending.set(id, {resolve, reject});
                port.postMessage(id + '\\n' + name + '\\n' + data);
              });
            }
          };
          port.postMessage('ready');
        """, JSONObject.quote(entry), JSONObject.quote(handler))
        + bootstrap + "\n})();";
  }

  void onCommit() {
    if (sender != null && !session.closed()) sender.postMessage("ready");
  }

  // A page can address the injected port directly. Validate one object before placing it
  // inside the controller's argument array, without recursively materializing untrusted JSON.
  private static boolean singleMessage(String data) {
    try (JsonReader reader = new JsonReader(new StringReader(data))) {
      if (reader.peek() != JsonToken.BEGIN_OBJECT) return false;
      reader.skipValue();
      return reader.peek() == JsonToken.END_DOCUMENT;
    } catch (IOException | NumberFormatException e) {
      return false;
    }
  }

  @Override
  public void onPostMessage(WebView source, WebMessageCompat message, Uri origin,
                            boolean mainFrame, JavaScriptReplyProxy proxy) {
    if (source != view || !mainFrame || origin == null || proxy == null || message == null
        || !session.origin.equals(origin.toString())
        || session.closed() || message.getType() != WebMessageCompat.TYPE_STRING) return;
    String data = message.getData();
    if (data == null) return;
    if ("unavailable".equals(data)) {
      invalidate.run();
      return;
    }
    if ("ready".equals(data) && sender == null) {
      sender = proxy;
      if (session.active(view.getUrl())) onCommit();
      return;
    }
    String[] parts = data.split("\n", 3);
    if (proxy != sender || parts.length != 3 || !parts[0].matches("[1-9][0-9]{0,15}")
        || !singleMessage(parts[2])
        || !session.accepts(view.getUrl(), origin.toString(), mainFrame, parts[1])) return;
    JavaScriptHandlerFunctionData call = new JavaScriptHandlerFunctionData(
        session.origin, session.entry, true, "[" + parts[2] + "]");
    Map<String, Object> args = new HashMap<>();
    args.put("handlerName", session.handler);
    args.put("data", call.toMap());
    channel.invokeMethod("onCallJsHandler", args, new MethodChannel.Result() {
      @Override
      public void success(Object result) {
        if (!session.closed() && session.active(view.getUrl()) && sender == proxy) {
          String response = result instanceof String ? ",true," + result : ",false,null";
          proxy.postMessage("[" + parts[0] + response + "]");
        }
      }

      @Override
      public void error(String code, String message, Object details) {
        success(null);
      }

      @Override
      public void notImplemented() {
        success(null);
      }
    });
  }
}
