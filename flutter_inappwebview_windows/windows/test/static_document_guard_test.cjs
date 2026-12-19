// Run with node windows/test/static_document_guard_test.cjs.
const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const {join} = require('node:path');
const vm = require('node:vm');

// Exercise the literal guard before the per-document URL and handler are appended.
const cpp = readFileSync(join(__dirname, '../in_app_webview/static_document.cpp'), 'utf8');
const prefix = cpp.split('auto source = R"JS(')[1].split('if (window !== window.top')[0];
const guard = prefix + 'window.reachedBootstrap = true; })();';

function install(blockOverride) {
  class Navigator {
    get clipboard() { throw new Error('Clipboard getter must never run'); }
  }
  class Document {
    execCommand() { throw new Error('Clipboard command must never run'); }
  }
  if (blockOverride) {
    Object.defineProperty(Navigator.prototype, 'clipboard', {configurable: false});
  }
  const listeners = new Map();
  const window = {
    Navigator, Document, navigator: new Navigator(), document: new Document(),
    addEventListener(type, callback, capture) { listeners.set(type, {callback, capture}); },
    stop() { this.stopped = true; }
  };
  window.window = window;
  vm.runInNewContext(guard, window);
  return {window, listeners};
}

const {window, listeners} = install(false);
assert.equal(window.reachedBootstrap, true);
assert.equal(window.document.execCommand, undefined);
for (const [target, name] of [[window.navigator, 'clipboard'],
  [window.Navigator.prototype, 'clipboard'], [window.Document.prototype, 'execCommand']]) {
  const property = Object.getOwnPropertyDescriptor(target, name);
  assert.equal(property.get, undefined);
  assert.equal(property.value, undefined);
  assert.equal(property.configurable, false);
  assert.equal(property.writable, false);
  assert.equal(Reflect.defineProperty(target, name, {value: 'unmasked'}), false);
}
for (const type of ['copy', 'cut', 'paste']) {
  const {capture, callback} = listeners.get(type);
  assert.equal(capture, true);
  const event = {
    stopImmediatePropagation() { this.stopped = true; },
    preventDefault() { this.prevented = true; }
  };
  callback(event);
  assert.equal(event.stopped, true);
  assert.equal(event.prevented, true);
}
const failure = install(true).window;
assert.equal(failure.stopped, true);
assert.equal(failure.reachedBootstrap, undefined);
