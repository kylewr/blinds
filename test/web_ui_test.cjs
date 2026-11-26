// Run with: node test/web_ui_test.cjs
// Exercise the embedded UI's real WebSocket handlers without an ESP32.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

const source = fs.readFileSync('src/web/web_ui.h', 'utf8');
const script = source.split('<script>')[1].split('</script>')[0];
const elements = new Map();
function element(id) {
  if (!elements.has(id)) elements.set(id, {
    textContent: '', style: {}, dataset: {}, classList: {toggle() {}, remove() {}},
    value: '', checked: false
  });
  return elements.get(id);
}
let now = 10000;
let socket;
let refresh;
const context = {
  document: {querySelector: element, querySelectorAll: () => []},
  window: {addEventListener() {}}, location: {host: 'test.local'},
  Date: {now: () => now},
  setInterval: fn => { refresh = fn; }, setTimeout() {}, clearTimeout() {},
  WebSocket: class { constructor() { socket = this; } }
};
vm.runInNewContext(script, context);
const text = id => element('#' + id).textContent;
const level = () => element('#stallPanel').dataset.level;
function send(type, stall) { socket.onmessage({data: JSON.stringify({type, stall})}); }
const clear = {mode: 'clear', level: 'ok', label: 'Load below stall threshold',
  detail: 'Headroom available', hasSample: true, loadValid: true,
  result: 300, threshold: 200, ageMs: 10};

assert.equal(level(), 'unknown');
socket.onopen();
assert.equal(text('stallLabel'), 'Waiting for status');
send('snapshot', clear);
assert.equal(level(), 'ok');
assert.equal(text('stallResult'), 300);
assert.equal(text('stallMargin'), '+100');
assert.equal(element('#stallMarker').style.display, 'block');

send('telemetry', {...clear, mode: 'near_stall', level: 'warning', result: 220});
assert.equal(level(), 'warning');
assert.equal(text('stallMargin'), '+20');
send('diagnostics', {...clear, mode: 'stall', level: 'fault', result: 190,
  label: 'Stall / overload indication'});
assert.equal(level(), 'fault');
assert.equal(text('stallLabel'), 'Stall / overload indication');
assert.equal(text('stallMargin'), '-10');

send('telemetry', {...clear, mode: 'spreadcycle', level: 'unknown', loadValid: false});
assert.equal(text('stallResult'), 300); // Raw reading remains visible, uninterpreted.
assert.equal(text('stallMargin'), '—');
assert.equal(element('#stallFill').style.width, '0%');
assert.equal(element('#stallMarker').style.display, 'none');

send('telemetry', clear);
now += 1600;
refresh();
assert.equal(level(), 'unknown');
assert.equal(text('stallResult'), '—');
send('telemetry', {...clear, hasSample: false, loadValid: false, mode: 'uart_fault',
  level: 'fault', label: 'UART fault latched'});
assert.equal(level(), 'fault');
assert.equal(text('stallLabel'), 'UART fault latched');

send('telemetry', clear);
now += 2100;
refresh();
assert.equal(text('stallLabel'), 'Telemetry interrupted');
assert.equal(level(), 'unknown');
socket.onclose();
assert.equal(text('stallLabel'), 'Connection unavailable');
assert.equal(text('stallThreshold'), '—');
socket.onopen();
assert.equal(text('stallLabel'), 'Waiting for status');
console.log('Web UI status, meter, freshness, disconnect, and reconnect checks passed.');
