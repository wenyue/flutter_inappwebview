package com.pichillilorenzo.flutter_inappwebview_android.webview;

import org.junit.Test;

import java.util.Collections;
import java.util.HashMap;
import java.util.Map;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

public class StaticDocumentSessionTest {
  private static final String ORIGIN = "http://127.0.0.1:4096";
  private static final String ENTRY = ORIGIN + "/web/index.html";
  private final StaticDocumentSession session = new StaticDocumentSession(ENTRY, ORIGIN, "host");
  private final Object navigation = new Object();

  @Test
  public void requiresEmptyUnsharedView() {
    assertTrue(StaticDocumentSession.emptyCreation(
        Collections.singletonMap("initialUserScripts", Collections.emptyList())));
    for (String key : new String[]{"initialUrlRequest", "initialFile", "initialData",
        "initialUserScripts", "keepAliveId", "headlessWebViewId", "windowId"}) {
      assertFalse(key, StaticDocumentSession.emptyCreation(Collections.singletonMap(key, "value")));
    }
  }

  @Test
  public void requiresDedicatedLoopbackOriginAndPath() {
    for (String origin : new String[]{"https://127.0.0.1:4096", "http://localhost:4096",
        "http://127.0.0.1", "http://127.0.0.1:0", "http://127.0.0.1:65536",
        "http://user@127.0.0.1:4096", "http://127.0.0.1:4096/path"}) {
      assertThrows(origin, IllegalArgumentException.class,
          () -> new StaticDocumentSession(origin + "/index.html", origin, "host"));
    }
    for (String url : new String[]{ORIGIN, ORIGIN + "/", ENTRY + "?", ENTRY + "#",
        ORIGIN + "@example.com/x", ORIGIN + "1/index.html", ORIGIN + "/a b"}) {
      assertThrows(url, IllegalArgumentException.class,
          () -> new StaticDocumentSession(url, ORIGIN, "host"));
    }
  }

  @Test
  public void rejectsInvalidHandlerFraming() {
    for (String handler : new String[]{null, "", " ", "host\nother", "host\r"}) {
      assertThrows(IllegalArgumentException.class, () -> new StaticDocumentSession(ENTRY, ORIGIN, handler));
    }
  }

  @Test
  public void closingBeforeCommitPreventsAdmission() {
    assertTrue(session.load(Collections.singletonMap("url", ENTRY)));
    assertTrue(session.start(navigation));
    assertTrue(session.request(ENTRY, "GET", true, false));
    session.close();
    assertFalse(session.commit(navigation, ENTRY));
    assertFalse(session.active(ENTRY));
    assertFalse(session.request(ORIGIN + "/app.js", "GET", false, false));
  }

  @Test
  public void preservesSnapshotSecurityHeadersWithoutAcceptingCookieOrRedirectHeaders() {
    Map<String, String> supplied = new HashMap<>();
    supplied.put("content-security-policy", "connect-src 'none'; worker-src 'none'");
    supplied.put("PERMISSIONS-POLICY", "camera=(), microphone=(), geolocation=()");
    supplied.put("X-DNS-Prefetch-Control", "off");
    supplied.put("X-Frame-Options", "DENY");
    supplied.put("Set-Cookie", "secret=1");
    supplied.put("Location", "https://example.com/");
    Map<String, String> headers = StaticDocumentSession.securityHeaders(supplied, true);
    assertEquals(supplied.get("content-security-policy"), headers.get("Content-Security-Policy"));
    assertEquals(supplied.get("PERMISSIONS-POLICY"), headers.get("Permissions-Policy"));
    assertEquals("off", headers.get("X-DNS-Prefetch-Control"));
    assertEquals("DENY", headers.get("X-Frame-Options"));
    assertEquals("no-referrer", headers.get("Referrer-Policy"));
    assertEquals("nosniff", headers.get("X-Content-Type-Options"));
    assertEquals("no-store", headers.get("Cache-Control"));
    assertFalse(headers.containsKey("Set-Cookie"));
    assertFalse(headers.containsKey("Location"));
  }

  @Test
  public void requiresBothDocumentPoliciesAndRejectsHeaderInjection() {
    assertNull(StaticDocumentSession.securityHeaders(null, true));
    Map<String, String> supplied = new HashMap<>();
    supplied.put("Permissions-Policy", "camera=()");
    assertNull(StaticDocumentSession.securityHeaders(supplied, true));
    supplied.put("Content-Security-Policy", "default-src 'self'");
    supplied.put("Permissions-Policy", "camera=()\r\nLocation: https://example.com");
    assertNull(StaticDocumentSession.securityHeaders(supplied, true));
    supplied.remove("Permissions-Policy");
    assertNull(StaticDocumentSession.securityHeaders(supplied, true));
    assertEquals("off", StaticDocumentSession.securityHeaders(null, false).get("X-DNS-Prefetch-Control"));
  }

  @Test
  public void onlyOneControllerGetMayLoad() {
    Map<String, Object> request = new HashMap<>();
    request.put("url", ENTRY);
    for (String key : new String[]{"body", "headers", "method"}) {
      request.put(key, "POST");
      assertFalse(session.load(request));
      request.remove(key);
    }
    assertFalse(session.load(Collections.singletonMap("url", ENTRY + "#other")));
    assertTrue(session.load(request));
    assertFalse(session.load(request));
  }

  @Test
  public void restrictsMainAndSubresourceSnapshotReads() {
    assertFalse(session.request(ENTRY, "GET", true, false));
    assertTrue(session.load(Collections.singletonMap("url", ENTRY)));
    assertFalse(session.request(ENTRY, "GET", false, false));
    assertFalse(session.request(ENTRY, "POST", true, false));
    assertFalse(session.request(ENTRY, "GET", true, true));
    assertFalse(session.request(ORIGIN + "/other", "GET", true, false));
    assertTrue(session.request(ENTRY, "GET", true, false));
    assertFalse(session.request(ENTRY, "GET", true, false));
    assertTrue(session.request(ORIGIN + "/app.js", "GET", false, false));
    for (String url : new String[]{ENTRY + "#", ENTRY + "?a", "https://example.org/font",
        ORIGIN + "1/asset.png", "content://example", "file:///android_asset/x"}) {
      assertFalse(url, session.request(url, "GET", false, false));
    }
  }

  @Test
  public void correlatesNativeNavigationAndRevokesLateCalls() {
    assertTrue(session.load(Collections.singletonMap("url", ENTRY)));
    assertTrue(session.start(navigation));
    assertFalse(session.start(new Object()));
    assertFalse(session.commit(navigation, ENTRY));
    assertTrue(session.request(ENTRY, "GET", true, false));
    assertFalse(session.accepts(ENTRY, ORIGIN, true, "host"));
    assertFalse(session.commit(new Object(), ENTRY));
    assertFalse(session.commit(navigation, ENTRY + "#"));
    assertTrue(session.commit(navigation, ENTRY));
    assertTrue(session.accepts(ENTRY, ORIGIN, true, "host"));
    assertFalse(session.accepts(ENTRY, ORIGIN, false, "host"));
    assertFalse(session.accepts(ENTRY, null, true, "host"));
    assertFalse(session.accepts(ENTRY, ORIGIN + "1", true, "host"));
    assertFalse(session.accepts(ENTRY, ORIGIN, true, "other"));
    assertFalse(session.accepts(ENTRY + "#", ORIGIN, true, "host"));
    session.close();
    session.close();
    assertFalse(session.accepts(ENTRY, ORIGIN, true, "host"));
    assertFalse(session.active(ENTRY));
    assertFalse(session.request(ENTRY, "GET", false, false));
    assertFalse(session.commit(navigation, ENTRY));
  }
}
