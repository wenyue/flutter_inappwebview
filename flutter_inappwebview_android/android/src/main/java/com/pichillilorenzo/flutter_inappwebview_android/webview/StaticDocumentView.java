package com.pichillilorenzo.flutter_inappwebview_android.webview;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.net.Uri;
import android.os.Build;
import android.os.Message;
import android.util.Log;
import android.view.View;
import android.webkit.JsPromptResult;
import android.webkit.JsResult;
import android.webkit.PermissionRequest;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.widget.FrameLayout;

import androidx.annotation.OptIn;
import androidx.annotation.RequiresApi;
import androidx.webkit.Navigation;
import androidx.webkit.Page;
import androidx.webkit.ProfileStore;
import androidx.webkit.WebNavigationClient;
import androidx.webkit.WebViewCompat;
import androidx.webkit.WebViewFeature;

import com.pichillilorenzo.flutter_inappwebview_android.types.WebResourceErrorExt;
import com.pichillilorenzo.flutter_inappwebview_android.types.WebResourceRequestExt;
import com.pichillilorenzo.flutter_inappwebview_android.webview.in_app_webview.InAppWebView;

import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;
import java.util.UUID;

import io.flutter.plugin.common.BinaryMessenger;
import io.flutter.plugin.common.MethodCall;
import io.flutter.plugin.common.MethodChannel;
import io.flutter.plugin.platform.PlatformView;

/** An empty, single-use view. No settings, scripts or delegates from ordinary views are inherited. */
@OptIn(markerClass = WebNavigationClient.ExperimentalNavigationCallback.class)
final class StaticDocumentView implements PlatformView, MethodChannel.MethodCallHandler {
  private static final String TAG = "StaticDocumentView";
  private static boolean retriedProfileCleanup;
  private final FrameLayout container;
  private final MethodChannel channel;
  private final Set<MethodChannel.Result> evaluations = new HashSet<>();
  private boolean closed;
  private WebView view;
  private String profile;
  private StaticDocumentSession session;
  private StaticDocumentClient client;
  private SharedPreferences pendingCleanup;
  private boolean destroyed = true;

  static Map<String, Object> support(Context context) {
    if (context == null || Build.VERSION.SDK_INT < 26) return null;
    try {
      if (!WebViewFeature.isFeatureSupported(WebViewFeature.MULTI_PROFILE)
          || !WebViewFeature.isFeatureSupported(WebViewFeature.WEB_MESSAGE_LISTENER)
          || !WebViewFeature.isFeatureSupported(WebViewFeature.DOCUMENT_START_SCRIPT)
          || !WebViewFeature.isFeatureSupported(WebViewFeature.NAVIGATION_CALLBACK_BASIC)) return null;
      PackageInfo info = WebViewCompat.getCurrentWebViewPackage(context);
      if (info == null || info.versionName == null || info.versionName.trim().isEmpty()) return null;
      Map<String, Object> proof = new HashMap<>();
      proof.put("protocol", 1);
      proof.put("engine", "android");
      proof.put("version", info.versionName);
      proof.put("features", Arrays.asList("mainFrameBridge", "originBoundBridge",
          "topLevelNavigationPolicy", "newWindowPolicy", "downloadPolicy", "isolatedStorage"));
      return proof;
    } catch (RuntimeException | LinkageError e) {
      // The installed provider and AndroidX can differ. No view has been created at this point.
      Log.w(TAG, "Static document support unavailable", e);
      return null;
    }
  }

  StaticDocumentView(Context context, int id, BinaryMessenger messenger, Map<String, Object> params) {
    container = new FrameLayout(context);
    channel = new MethodChannel(messenger, InAppWebView.METHOD_CHANNEL_NAME_PREFIX + id);
    channel.setMethodCallHandler(this);
    closed = !StaticDocumentSession.emptyCreation(params);
  }

  @Override
  public View getView() {
    return container;
  }

  @Override
  public void onMethodCall(MethodCall call, MethodChannel.Result result) {
    switch (call.method) {
      case "prepareStaticDocument":
        if (closed || session != null || Build.VERSION.SDK_INT < 26) {
          result.success(null);
          return;
        }
        Map<String, Object> prepared;
        try {
          prepared = prepare(call);
        } catch (RuntimeException | LinkageError e) {
          // Provider construction and guard installation can fail independently of feature probes.
          // A partially configured WebView cannot be used, even for a retry.
          Log.w(TAG, "Static document setup failed", e);
          prepared = null;
        }
        if (prepared == null) close();
        result.success(prepared);
        break;
      case "loadUrl":
        if (closed || session == null || !session.load(call.argument("urlRequest"))) {
          result.error(TAG, "Static document load denied", null);
          return;
        }
        try {
          view.loadUrl(session.entry);
        } catch (RuntimeException e) {
          // There is no safe way to resume after the provider starts an uncertain navigation.
          Log.w(TAG, "Static document load failed", e);
          invalidate();
          result.error(TAG, "Static document load failed", null);
          return;
        }
        result.success(true);
        break;
      case "evaluateJavascript":
        if (closed || session == null || !session.active(view.getUrl())
            || call.argument("contentWorld") != null || !(call.argument("source") instanceof String source)) {
          result.error(TAG, "No active static document", null);
          return;
        }
        evaluations.add(result);
        try {
          view.evaluateJavascript(source, value -> {
            if (evaluations.remove(result)) result.success(session.closed() ? null : value);
          });
        } catch (RuntimeException e) {
          // Flutter handles synchronous provider exceptions. Remove the outstanding result
          // before it can also be completed by a subsequent close.
          evaluations.remove(result);
          throw e;
        }
        break;
      case "closeStaticDocument":
        close();
        result.success(destroyed);
        break;
      default:
        result.notImplemented();
    }
  }

  @RequiresApi(26)
  private Map<String, Object> prepare(MethodCall call) {
    Context context = container.getContext();
    Map<String, Object> proof = support(context);
    String bootstrap = call.argument("bootstrap");
    if (proof == null || bootstrap == null || bootstrap.trim().isEmpty()
        || call.argument("userDataFolder") != null) return null;
    session = new StaticDocumentSession(call.argument("entryUrl"), call.argument("origin"),
        call.argument("handlerName"));

    // Chromium can retain an in-use profile until process exit. Only retry exact names from
    // previous interrupted sessions or failed deletions, before this process creates a view.
    pendingCleanup = context.getSharedPreferences(
        "com.pichillilorenzo.flutter_inappwebview_android.static_document_cleanup", Context.MODE_PRIVATE);
    if (!retriedProfileCleanup) {
      retriedProfileCleanup = true;
      for (Map.Entry<String, ?> record : pendingCleanup.getAll().entrySet()) {
        if (Boolean.TRUE.equals(record.getValue()) && record.getKey().startsWith("static-document-")) {
          deleteProfile(record.getKey());
        }
      }
    }

    // The first operation on a fresh WebView must select its profile. Incognito mode in the
    // ordinary view clears default-profile cookies and cannot isolate concurrent documents.
    String name = "static-document-" + UUID.randomUUID();
    // A killed process may never reach dispose. Persist ownership before the provider creates
    // any on-disk data, and fail closed if the journal cannot be committed.
    if (!pendingCleanup.edit().putBoolean(name, true).commit()) return null;
    profile = name;
    view = new WebView(context);
    WebViewCompat.setProfile(view, name);
    if (!name.equals(WebViewCompat.getProfile(view).getName())) return null;
    WebSettings settings = view.getSettings();
    settings.setBlockNetworkLoads(true);
    settings.setCacheMode(WebSettings.LOAD_NO_CACHE);
    settings.setDomStorageEnabled(false);
    settings.setMediaPlaybackRequiresUserGesture(true);
    settings.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
    settings.setAllowContentAccess(false);
    settings.setAllowFileAccess(false);
    settings.setGeolocationEnabled(false);
    settings.setSupportMultipleWindows(true);
    settings.setJavaScriptCanOpenWindowsAutomatically(false);
    settings.setJavaScriptEnabled(true);
    if (!settings.getBlockNetworkLoads() || settings.getAllowFileAccess()
        || settings.getAllowContentAccess() || !settings.supportMultipleWindows()
        || settings.getJavaScriptCanOpenWindowsAutomatically() || !settings.getJavaScriptEnabled()
        || !settings.getMediaPlaybackRequiresUserGesture() || settings.getDomStorageEnabled()
        || settings.getCacheMode() != WebSettings.LOAD_NO_CACHE) return null;
    view.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
    view.setWebChromeClient(new DenyChrome());
    view.setDownloadListener((url, agent, disposition, type, length) -> {});
    client = new StaticDocumentClient(session, this, channel);
    view.setWebViewClient(client);
    StaticDocumentBridge bridge = new StaticDocumentBridge(view, channel, session, this::invalidate);
    WebViewCompat.setWebNavigationClient(view, new NavigationGuard(bridge));
    bridge.install(bootstrap);
    container.addView(view);
    if (closed || session.closed()) return null;
    proof.put("entryUrl", session.entry);
    return proof;
  }

  void rendererGone(boolean crashed, int priority) {
    if (closed) return;
    close();
    Map<String, Object> details = new HashMap<>();
    details.put("didCrash", crashed);
    details.put("rendererPriorityAtExit", priority);
    channel.invokeMethod("onRenderProcessGone", details);
  }

  void invalidate() {
    if (closed) return;
    session.close();
    Map<String, Object> failure = new HashMap<>();
    failure.put("request", new WebResourceRequestExt(session.entry, Collections.emptyMap(),
        false, false, true, "GET").toMap());
    failure.put("error", new WebResourceErrorExt(-1, "Static document unavailable").toMap());
    close();
    channel.invokeMethod("onReceivedError", failure);
  }

  private void close() {
    if (closed) return;
    closed = true;
    if (session != null) session.close();
    if (client != null) client.cancelRequests();
    for (MethodChannel.Result result : evaluations) result.success(null);
    evaluations.clear();
    if (view != null) {
      try {
        container.removeView(view);
        view.destroy();
      } catch (RuntimeException | LinkageError e) {
        // Partial provider setup can also break teardown. Keep the session revoked, report the
        // failed destroy to close callers and preserve the original preparation outcome.
        Log.w(TAG, "Static document teardown failed", e);
        destroyed = false;
      }
      view = null;
    }
    if (profile != null) deleteProfile(profile);
  }

  private void deleteProfile(String name) {
    try {
      // AndroidX returns false only for an absent profile, including death between journaling
      // and setProfile. Both normal outcomes retire this entry. Exceptions leave it for retry.
      ProfileStore.getInstance().deleteProfile(name);
      pendingCleanup.edit().remove(name).apply();
    } catch (RuntimeException | LinkageError e) {
      // A provider may keep a destroyed view's profile in memory or fail partway through setup.
      // No other view may use this name, so deletion can safely wait for a new process.
      Log.w(TAG, "Static document profile deletion deferred", e);
    }
  }

  @Override
  public void dispose() {
    close();
    channel.setMethodCallHandler(null);
  }

  private final class NavigationGuard implements WebNavigationClient {
    private final StaticDocumentBridge bridge;

    NavigationGuard(StaticDocumentBridge bridge) {
      this.bridge = bridge;
    }

    @Override
    public void onNavigationStarted(Navigation navigation) {
      if (navigation.wasInitiatedByPage() || navigation.isSameDocument() || navigation.isReload()
          || navigation.isHistory() || navigation.isRestore() || !session.start(navigation)) invalidate();
    }

    @Override
    public void onNavigationRedirected(Navigation navigation) {
      invalidate();
    }

    @Override
    public void onNavigationCompleted(Navigation navigation) {
      if (closed) return;
      if (!navigation.didCommit() || navigation.didCommitErrorPage() || navigation.getPage() == null
          || navigation.getStatusCode() != 200 || !session.commit(navigation, view.getUrl())) {
        invalidate();
        return;
      }
      bridge.onCommit();
    }

    @Override public void onPageDeleted(Page page) {}
    @Override public void onPageLoadEventFired(Page page) {}
    @Override public void onPageDomContentLoadedEventFired(Page page) {}
    @Override public void onFirstContentfulPaint(Page page) {}
  }

  // Never delegate to a platform picker, permission prompt, dialog or a new browsing context.
  @RequiresApi(26)
  private static final class DenyChrome extends WebChromeClient {
    @Override public void onPermissionRequest(PermissionRequest request) {
      request.deny();
    }

    @Override public boolean onShowFileChooser(WebView v, ValueCallback<Uri[]> result, FileChooserParams params) {
      result.onReceiveValue(null);
      return true;
    }

    @Override public boolean onCreateWindow(WebView v, boolean dialog, boolean gesture, Message msg) {
      return false;
    }

    @Override public boolean onJsAlert(WebView v, String url, String text, JsResult result) {
      result.cancel();
      return true;
    }

    @Override public boolean onJsConfirm(WebView v, String url, String text, JsResult result) {
      result.cancel();
      return true;
    }

    @Override public boolean onJsPrompt(WebView v, String url, String text, String value, JsPromptResult result) {
      result.cancel();
      return true;
    }

    @Override public boolean onJsBeforeUnload(WebView v, String url, String text, JsResult result) {
      result.confirm();
      return true;
    }
  }
}
