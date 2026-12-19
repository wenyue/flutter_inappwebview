package com.pichillilorenzo.flutter_inappwebview_android.webview;

import android.graphics.Bitmap;
import android.os.Handler;
import android.os.Looper;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import androidx.annotation.RequiresApi;

import com.pichillilorenzo.flutter_inappwebview_android.types.WebResourceRequestExt;

import java.io.ByteArrayInputStream;
import java.util.Collections;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

import io.flutter.plugin.common.MethodChannel;

/** Serves the host's verified snapshot. Returning null would let WebView attempt a network load. */
@RequiresApi(26)
final class StaticDocumentClient extends WebViewClient {
  private final StaticDocumentSession session;
  private final StaticDocumentView owner;
  private final MethodChannel channel;
  private final Set<SnapshotResult> requests = new HashSet<>();
  private final Handler ui = new Handler(Looper.getMainLooper());

  StaticDocumentClient(StaticDocumentSession session, StaticDocumentView owner, MethodChannel channel) {
    this.session = session;
    this.owner = owner;
    this.channel = channel;
  }

  @Override
  public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
    return true;
  }

  @Override
  public void onPageStarted(WebView view, String url, Bitmap favicon) {
    if (!session.entry.equals(url)) {
      owner.invalidate();
    } else if (!session.closed()) {
      channel.invokeMethod("onLoadStart", Collections.singletonMap("url", url));
    }
  }

  @Override
  public void onPageFinished(WebView view, String url) {
    if (session.active(url)) channel.invokeMethod("onLoadStop", Collections.singletonMap("url", url));
  }

  @Override
  public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
    if (request.isForMainFrame()) owner.invalidate();
  }

  @Override
  public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
    owner.rendererGone(detail.didCrash(), detail.rendererPriorityAtExit());
    return true;
  }

  @Override
  public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
    boolean main = request.isForMainFrame();
    String url = request.getUrl().toString();
    if (session.request(url, request.getMethod(), main, request.isRedirect())) {
      WebResourceResponse response = snapshot(url, main);
      if (!session.closed() && response != null) return response;
    }
    if (main) {
      session.close();
      ui.post(owner::invalidate);
    }
    return new WebResourceResponse("text/plain", "utf-8", 403, "Forbidden",
        Collections.emptyMap(), new ByteArrayInputStream(new byte[0]));
  }

  void cancelRequests() {
    synchronized (requests) {
      for (SnapshotResult request : requests) request.done.countDown();
    }
  }

  private WebResourceResponse snapshot(String url, boolean main) {
    // Interception runs on WebView's IO thread. A detached Flutter engine need not reply.
    SnapshotResult result = new SnapshotResult();
    synchronized (requests) {
      if (session.closed()) return null;
      requests.add(result);
    }
    ui.post(() -> {
      if (session.closed()) {
        result.success(null);
        return;
      }
      WebResourceRequestExt request = new WebResourceRequestExt(url, Collections.emptyMap(),
          false, false, main, "GET");
      channel.invokeMethod("shouldInterceptRequest", request.toMap(), result);
    });
    try {
      if (!result.done.await(10, TimeUnit.SECONDS)) return null;
    } catch (InterruptedException e) {
      Thread.currentThread().interrupt();
      return null;
    } finally {
      synchronized (requests) {
        requests.remove(result);
      }
    }

    if (session.closed() || !(result.response instanceof Map<?, ?> response)
        || !Integer.valueOf(200).equals(response.get("statusCode"))
        || !(response.get("contentType") instanceof String mime)
        || main && !"text/html".equalsIgnoreCase(mime)
        || !(response.get("data") instanceof byte[] bytes)) return null;

    Map<String, String> headers = StaticDocumentSession.securityHeaders(response.get("headers"), main);
    if (headers == null) return null;
    String encoding = response.get("contentEncoding") instanceof String value ? value : null;
    return new WebResourceResponse(mime, encoding, 200, "OK", headers, new ByteArrayInputStream(bytes));
  }

  private static final class SnapshotResult implements MethodChannel.Result {
    final CountDownLatch done = new CountDownLatch(1);
    Object response;

    @Override
    public void success(Object result) {
      response = result;
      done.countDown();
    }

    @Override
    public void error(String code, String message, Object details) {
      done.countDown();
    }

    @Override
    public void notImplemented() {
      done.countDown();
    }
  }
}
