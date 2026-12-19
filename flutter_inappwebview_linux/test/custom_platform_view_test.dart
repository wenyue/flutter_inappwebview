import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_inappwebview_linux/src/in_app_webview/custom_platform_view.dart';
import 'package:flutter_test/flutter_test.dart';

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  const manager = MethodChannel(
    'com.pichillilorenzo/flutter_inappwebview_manager',
  );
  final messenger =
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
  tearDown(() => messenger.setMockMethodCallHandler(manager, null));

  testWidgets('unmount during creation releases only the late texture', (
    tester,
  ) async {
    final created = Completer<int>();
    final disposed = <int>[];
    final attached = <int>[];
    messenger.setMockMethodCallHandler(manager, (call) async {
      if (call.method == 'createInAppWebView') {
        return await created.future;
      }
      expect(call.method, 'dispose');
      disposed.add(call.arguments['id'] as int);
      return true;
    });
    await tester.pumpWidget(
      CustomPlatformView(onPlatformViewCreated: attached.add),
    );
    await tester.pumpWidget(const SizedBox());
    expect(disposed, isEmpty);
    created.complete(103);
    await tester.pump();
    expect(attached, isEmpty);
    expect(disposed, [103]);
    expect(tester.takeException(), isNull);
  });

  testWidgets('failed creation does not dispose a nonexistent texture', (
    tester,
  ) async {
    final calls = <String>[];
    messenger.setMockMethodCallHandler(manager, (call) async {
      calls.add(call.method);
      throw PlatformException(code: 'INVALID_ARGUMENTS');
    });
    final controller = CustomPlatformViewController();
    await expectLater(
      controller.initialize(),
      throwsA(isA<PlatformException>()),
    );
    var disposed = false;
    unawaited(controller.dispose().then((_) => disposed = true));
    await tester.pump();
    expect(disposed, isTrue);
    expect(calls, ['createInAppWebView']);
  });
}
