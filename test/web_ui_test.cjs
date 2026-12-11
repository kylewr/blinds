// Run with: node test/web_ui_test.cjs
// Exercise the embedded UI's real WebSocket handlers without an ESP32.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

const source = fs.readFileSync('src/web/web_ui.h', 'utf8');
const script = source.split('<script>')[1].split('</script>')[0];
const elements = new Map();
const initialValues = new Map([...source.matchAll(/<input id="([^"]+)"[^>]*value="([^"]*)"/g)]
  .map(([, id, value]) => ['#' + id, value]));
function element(id) {
  if (!elements.has(id)) elements.set(id, {
    textContent: '', style: {}, dataset: {}, classList: {toggle() {}, remove() {}},
    value: initialValues.get(id) || '', checked: false,
    attributes: {}, setAttribute(name, value) { this.attributes[name] = value; }
  });
  return elements.get(id);
}
let now = 10000;
let socket;
let refresh;
const commands = [];
const context = {
  document: {querySelector: element, querySelectorAll: () => []},
  window: {addEventListener() {}}, location: {host: 'test.local'},
  Date: {now: () => now},
  setInterval: fn => { refresh = fn; }, setTimeout() {}, clearTimeout() {},
  WebSocket: class {
    constructor() { socket = this; this.readyState = 1; }
    send(message) { commands.push(JSON.parse(message)); }
  }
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

function servoState(overrides = {}, type = 'telemetry') {
  socket.onmessage({data: JSON.stringify({type, servo: {
    attached: false, angle: 135, pulseUs: 1500,
    minimumUs: 500, maximumUs: 2500, sweepActive: false,
    sweepCompleted: 0, ...overrides
  }})});
}
function input(id, value) {
  element('#' + id).value = String(value);
  element('#' + id).oninput();
}
function click(id) { element('#' + id).onclick(); }
function lastCommand(type, payload) {
  assert.equal(commands.at(-1).type, type);
  assert.deepEqual(commands.at(-1).payload, payload);
}

assert.equal(text('servoTarget'), '135° · 1500 µs');
servoState({pulseUs: 2000, angle: 202}, 'snapshot');
assert.equal(element('#servoAngle').value, '202');
assert.equal(text('servoTarget'), '202° · 2000 µs');

// Dragging and choosing presets preview the target without sending motion.
input('servoAngle', 90);
assert.equal(text('servoTarget'), '90° · 1166 µs');
assert.equal(element('#servoPulse').value, '1166');
assert.equal(commands.length, 0);
// Periodic state must not overwrite an unsubmitted target.
servoState();
assert.equal(text('servoTarget'), '90° · 1166 µs');
click('setAngle');
lastCommand('servoAngle', {angle: 90});

for (const [angle, pulseUs] of [[0, 500], [90, 1166], [180, 1833], [270, 2500]]) {
  const before = commands.length;
  click('servoPreset' + angle);
  assert.equal(text('servoTarget'), `${angle}° · ${pulseUs} µs`);
  assert.equal(element('#servoPreset' + angle).attributes['aria-pressed'], 'true');
  assert.equal(commands.length, before);
  click('setAngle');
  lastCommand('servoAngle', {angle});
}

// A pulse edit updates the angle immediately, preserving the exact pulse on Set.
input('servoPulse', 2000);
assert.equal(element('#servoAngle').value, '202');
assert.equal(text('servoTarget'), '202° · 2000 µs');
click('setAngle');
lastCommand('servoPulse', {pulseUs: 2000});
input('servoAngle', 180);
click('setPulse');
lastCommand('servoAngle', {angle: 180});

// Applied range changes recalculate presets and the selected angle's pulse.
servoState({minimumUs: 1000, maximumUs: 2200});
assert.equal(text('servoTarget'), '180° · 1800 µs');
assert.equal(text('servoPreset90'), '90° · 1400 µs');
assert.equal(text('servoPreset270'), '270° · 2200 µs');
assert.equal(element('#servoPulse').min, '1000');
assert.equal(element('#servoPulse').max, '2200');
assert.equal(element('#servoMin').value, '1000');
input('servoPulse', 1600);
assert.equal(text('servoTarget'), '135° · 1600 µs');
servoState({minimumUs: 1200, maximumUs: 2000});
assert.equal(text('servoTarget'), '135° · 1600 µs');
assert.equal(text('servoPreset90'), '90° · 1466 µs');
servoState({minimumUs: 1700, maximumUs: 2000});
assert.equal(text('servoTarget'), '0° · 1700 µs');

// In-progress endpoint edits survive telemetry and do not change the applied mapping.
element('#servoMin').value = '1800';
servoState({minimumUs: 1700, maximumUs: 2000});
assert.equal(element('#servoMin').value, '1800');
click('servoPreset90');
assert.equal(text('servoTarget'), '90° · 1800 µs');

for (const value of ['', 'abc', '1800.5', '1600', '2100']) {
  const before = commands.length;
  input('servoPulse', value);
  assert.match(text('servoTarget'), /Enter a whole pulse/);
  click('setPulse');
  assert.equal(commands.length, before);
}
click('servoPreset180');
assert.equal(text('servoTarget'), '180° · 1900 µs');
click('setPulse');
lastCommand('servoAngle', {angle: 180});
console.log('Servo target preview, 90° presets, pulse/range synchronization, and command checks passed.');
