package com.pichillilorenzo.flutter_inappwebview_android.webview;

import java.net.URI;
import java.net.URISyntaxException;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Coordinates the UI thread and the resource interception thread for one document. */
final class StaticDocumentSession {
  final String entry;
  final String origin;
  final String handler;

  private boolean loading;
  private Object navigation;
  private boolean entryRequested;
  private boolean committed;
  private boolean closed;

  static boolean emptyCreation(Map<String, Object> params) {
    Object scripts = params.get("initialUserScripts");
    return params.get("initialUrlRequest") == null && params.get("initialFile") == null
        && params.get("initialData") == null && params.get("windowId") == null
        && params.get("headlessWebViewId") == null && params.get("keepAliveId") == null
        && (scripts == null || scripts instanceof List<?> list && list.isEmpty());
  }

  StaticDocumentSession(String entry, String origin, String handler) {
    if (!allowedUrl(entry, origin) || handler == null || handler.trim().isEmpty()
        || handler.contains("\n") || handler.contains("\r")) {
      throw new IllegalArgumentException("Invalid static document settings");
    }
    this.entry = entry;
    this.origin = origin;
    this.handler = handler;
  }

  private static boolean allowedUrl(String url, String origin) {
    if (url == null || origin == null) return false;
    try {
      URI uri = new URI(url);
      int port = uri.getPort();
      return port > 0 && port <= 65535 && origin.equals("http://127.0.0.1:" + port)
          && url.startsWith(origin + "/") && uri.getRawQuery() == null
          && uri.getRawFragment() == null && uri.getRawPath().length() > 1;
    } catch (URISyntaxException e) {
      return false;
    }
  }

  static Map<String, String> securityHeaders(Object supplied, boolean main) {
    Map<String, String> headers = new HashMap<>();
    if (supplied instanceof Map<?, ?> map) {
      for (Map.Entry<?, ?> header : map.entrySet()) {
        if (!(header.getKey() instanceof String key) || !(header.getValue() instanceof String value)
            || value.trim().isEmpty() || value.contains("\r") || value.contains("\n")) continue;
        if ("Content-Security-Policy".equalsIgnoreCase(key)) headers.put("Content-Security-Policy", value);
        if ("Permissions-Policy".equalsIgnoreCase(key)) headers.put("Permissions-Policy", value);
      }
    }
    if (main && (!headers.containsKey("Content-Security-Policy")
        || !headers.containsKey("Permissions-Policy"))) return null;
    headers.put("X-DNS-Prefetch-Control", "off");
    headers.put("X-Frame-Options", "DENY");
    headers.put("X-Content-Type-Options", "nosniff");
    headers.put("Cache-Control", "no-store");
    headers.put("Referrer-Policy", "no-referrer");
    return headers;
  }

  synchronized boolean load(Map<?, ?> request) {
    if (closed || loading || request == null || !entry.equals(request.get("url"))) return false;
    Object method = request.get("method");
    Object headers = request.get("headers");
    if (method != null && !"GET".equals(method)) return false;
    if (headers != null && !(headers instanceof Map<?, ?> map && map.isEmpty())) return false;
    if (request.get("body") != null) return false;
    loading = true;
    return true;
  }

  synchronized boolean start(Object candidate) {
    if (!loading || closed || navigation != null || candidate == null) return false;
    navigation = candidate;
    return true;
  }

  synchronized boolean request(String url, String method, boolean mainFrame, boolean redirect) {
    if (closed || !loading || redirect || !"GET".equals(method) || !allowedUrl(url, origin)) {
      return false;
    }
    if (!mainFrame) return entryRequested;
    if (entryRequested || !entry.equals(url)) return false;
    entryRequested = true;
    return true;
  }

  synchronized boolean commit(Object candidate, String url) {
    if (closed || committed || !entryRequested || navigation == null || navigation != candidate
        || !entry.equals(url)) return false;
    committed = true;
    return true;
  }

  synchronized boolean active(String url) {
    return !closed && committed && entry.equals(url);
  }

  synchronized boolean accepts(String url, String sender, boolean mainFrame, String name) {
    return mainFrame && origin.equals(sender) && handler.equals(name) && active(url);
  }

  synchronized boolean closed() {
    return closed;
  }

  synchronized void close() {
    closed = true;
  }
}
