import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_inappwebview/flutter_inappwebview.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:integration_test/integration_test.dart';

const _manager = MethodChannel(
  'com.pichillilorenzo/flutter_inappwebview_manager',
);
const _timeout = Duration(seconds: 20);

void main() {
  IntegrationTestWidgetsFlutterBinding.ensureInitialized();
  testWidgets('a static document binds its bridge and storage to one native view', (
    tester,
  ) async {
    final engine = await _manager.invokeMapMethod<String, dynamic>(
      'getStaticDocumentSupport',
    );
    expect(
      engine,
      isNotNull,
      reason: 'A supported native WebView is required.',
    );
    expect(engine!['protocol'], 1);
    expect(
      engine['engine'],
      Platform.isAndroid
          ? 'android'
          : Platform.isWindows
          ? 'webview2'
          : 'wpe',
    );
    expect(engine['version'], isNotEmpty);
    expect(
      engine['features'],
      containsAll([
        'mainFrameBridge',
        'originBoundBridge',
        'topLevelNavigationPolicy',
        'newWindowPolicy',
        'downloadPolicy',
        'isolatedStorage',
      ]),
    );

    final server = await HttpServer.bind(InternetAddress.loopbackIPv4, 0);
    addTearDown(() => server.close(force: true));
    final other = await HttpServer.bind(InternetAddress.loopbackIPv4, 0);
    addTearDown(() => other.close(force: true));
    final origin = 'http://127.0.0.1:${server.port}';
    final entry = '$origin/index.html';
    final otherOrigin = 'http://127.0.0.1:${other.port}';
    // Only this test allows the second loopback origin in both CSP and CORS.
    // A native policy failure must reach the other listener and fail the test.
    final headers = {
      'Content-Security-Policy':
          "default-src 'self'; base-uri 'none'; frame-src 'none'; "
          "worker-src 'none'; connect-src 'self' $otherOrigin; object-src 'none'; form-action 'none'",
      'Permissions-Policy': 'camera=(), microphone=(), geolocation=()',
      'Cache-Control': 'no-store',
      'X-DNS-Prefetch-Control': 'off',
    };
    final resources = {
      entry: ('text/html', '<!doctype html><script src="/check.js"></script>'),
      '$origin/data.json': ('application/json', '{"count": 42}'),
      '$origin/check.js': (
        'application/javascript',
        '''
        (async () => {
          let old = null;
          if (window.localStorage) {
            old = localStorage.getItem('prior');
            localStorage.setItem('prior', 'another document');
          }
          const marker = 'static_document_probe=1';
          const priorCookie = document.cookie.includes(marker);
          document.cookie = marker + '; Path=/; SameSite=Strict';
          const wroteCookie = document.cookie.includes(marker);
          const answer = await window.probe({kind: 'hello', old, priorCookie, wroteCookie});
          let rejected = false;
          try { await window.probe({kind: 'error'}); }
          catch (e) { rejected = !String(e).includes('private-sentinel'); }
          let count = null;
          try {
            const data = await fetch('./data.json', {cache: 'no-store'});
            count = (await data.json()).count;
          } catch (_) {}
          let blocked = false;
          try { await fetch('$otherOrigin/blocked'); } catch (_) { blocked = true; }
          window.open('/popup');
          await window.probe({kind: 'done', answer, count, blocked, rejected});
        })();
      ''',
      ),
    };
    final unexpected = <String>[];
    final served = <String>[];
    other.listen((request) {
      request.response.headers.set('Access-Control-Allow-Origin', origin);
      unexpected.add(request.uri.path);
      unawaited(request.response.close());
    });
    server.listen((request) {
      final url = '$origin${request.uri}';
      final item = resources[url];
      if (item == null) {
        if (request.uri.path != '/favicon.ico') {
          unexpected.add(request.uri.path);
        }
        request.response.statusCode = HttpStatus.notFound;
      } else {
        served.add(url);
        headers.forEach(request.response.headers.set);
        request.response.headers.contentType = ContentType.parse(item.$1);
        request.response.write(item.$2);
      }
      unawaited(request.response.close());
    });

    // Reuse the same URL and port so a shared profile would leak the first marker.
    for (var attempt = 0; attempt < 2; ++attempt) {
      final created = Completer<InAppWebViewController>();
      final finished = Completer<void>();
      final exited = Completer<void>();
      Directory? folder;
      WebViewEnvironment? environment;
      if (Platform.isWindows) {
        folder = await Directory.systemTemp.createTemp('static-document-');
        environment = await WebViewEnvironment.create(
          settings: WebViewEnvironmentSettings(
            userDataFolder: folder.path,
            exclusiveUserDataFolderAccess: true,
          ),
        );
        environment.onBrowserProcessExited = (_) {
          if (!exited.isCompleted) exited.complete();
        };
      }
      final messages = <JavaScriptHandlerFunctionData>[];
      final intercepted = <String>[];
      try {
        await tester.pumpWidget(
          Directionality(
            textDirection: TextDirection.ltr,
            child: InAppWebView(
              webViewEnvironment: environment,
              initialSettings: _StaticSettings(),
              onWebViewCreated: created.complete,
              shouldInterceptRequest: (_, request) {
                final url = request.url.rawValue;
                final item = resources[url];
                if (item != null) intercepted.add(url);
                return WebResourceResponse(
                  data: Uint8List.fromList(utf8.encode(item?.$2 ?? '')),
                  contentType: item?.$1 ?? 'text/plain',
                  contentEncoding: 'utf-8',
                  statusCode: item == null ? 403 : 200,
                  reasonPhrase: item == null ? 'Forbidden' : 'OK',
                  headers: headers,
                );
              },
            ),
          ),
        );
        final controller = await created.future.timeout(_timeout);
        final channel = MethodChannel(
          'com.pichillilorenzo/flutter_inappwebview_${controller.getViewId()}',
        );
        final report = await channel
            .invokeMapMethod<String, dynamic>('prepareStaticDocument', {
              'entryUrl': entry,
              'origin': origin,
              'handlerName': 'probe',
              'bootstrap':
                  "window.probe = data => window.flutter_inappwebview.callHandler('probe', data);",
              if (folder != null) 'userDataFolder': folder.path,
            })
            .timeout(_timeout);
        expect(report, {...engine, 'entryUrl': entry});
        controller.addJavaScriptHandler(
          handlerName: 'probe',
          callback: (JavaScriptHandlerFunctionData data) {
            messages.add(data);
            final message = data.args.single as Map;
            if (message['kind'] == 'error') {
              throw Exception('private-sentinel');
            }
            if (message['kind'] == 'done' && !finished.isCompleted) {
              finished.complete();
            }
            return 'ack';
          },
        );
        await controller.loadUrl(urlRequest: URLRequest(url: WebUri(entry)));
        await finished.future.timeout(_timeout);
        expect(messages, hasLength(3));
        for (final message in messages) {
          expect(message.isMainFrame, isTrue);
          expect(message.origin.rawValue, origin);
          expect(message.requestUrl.rawValue, entry);
        }
        expect(messages.first.args.single, {
          'kind': 'hello',
          'old': null,
          'priorCookie': false,
          'wroteCookie': true,
        });
        expect(messages.last.args.single, {
          'kind': 'done',
          'answer': 'ack',
          'count': 42,
          'blocked': true,
          'rejected': true,
        });
        expect(
          await controller.evaluateJavascript(source: 'location.href'),
          entry,
        );
        if (Platform.isAndroid) {
          expect(intercepted, containsAll(resources.keys));
          expect(served, isEmpty);
        } else {
          expect(served, containsAll(resources.keys));
          served.clear();
        }
        expect(
          await channel
              .invokeMethod<bool>('closeStaticDocument')
              .timeout(_timeout),
          isTrue,
        );
      } finally {
        await tester.pumpWidget(const SizedBox());
        if (environment != null) {
          try {
            await exited.future.timeout(_timeout);
          } finally {
            await environment.dispose();
          }
          await folder!.delete(recursive: true);
        }
      }
    }
    expect(unexpected, isEmpty);
  });
}

class _StaticSettings extends InAppWebViewSettings {
  _StaticSettings() : super(incognito: true, useShouldInterceptRequest: true);

  @override
  Map<String, dynamic> toMap({EnumMethod? enumMethod}) =>
      super.toMap(enumMethod: enumMethod)..['staticDocument'] = true;
}
