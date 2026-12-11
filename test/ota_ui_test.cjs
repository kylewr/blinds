// Run with: node test/ota_ui_test.cjs [path/to/firmware.bin]
// Exercise the actual embedded update UI, including its asynchronous upload flow.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const script = fs.readFileSync('src/web/ota_ui.h', 'utf8').split('<script>')[1].split('</script>')[0];

function fixture() {
  const bytes = Buffer.alloc(6000);
  bytes[0] = 233; bytes[12] = 5; bytes[23] = 1;
  bytes.writeUInt32LE(0xabcd5432, 32);
  bytes.write('BLNDOTA1', 288); bytes.writeUInt32LE(1, 296);
  bytes.write('blinds-web', 300); bytes.write('esp32c3', 316);
  bytes.write('c3-devkitc-02-v1', 328); bytes.write('0.2.0', 352);
  bytes.write('test', 392);
  bytes.fill(0x42, 176, 208);
  return bytes;
}

function harness(options = {}) {
  const elements = new Map();
  const element = id => {
    if (!elements.has(id)) elements.set(id, {textContent: '', value: '', disabled: ['install', 'cancel'].includes(id)});
    return elements.get(id);
  };
  const calls = [];
  let uploaded = false, xhr;
  const current = {version: '0.1.0', build: 'old', hardware: 'c3-devkitc-02-v1',
    maxSize: 1310720, locked: false, bootPending: false, imageId: ''};
  let readyPolls = 0;
  const context = {
    document: {getElementById: element}, Uint8Array, DataView, TextEncoder,
    btoa: s => Buffer.from(s, 'latin1').toString('base64'),
    setTimeout: fn => { queueMicrotask(fn); },
    fetch: async (path, init) => {
      calls.push({path, ...init});
      let data = {};
      let status = 200;
      if (options.badPassword) { status = 401; data = {error: 'Incorrect OTA password'}; }
      else if (path.endsWith('start')) data = {token: 'session-token'};
      else if (path.endsWith('status')) {
        data = {...current};
        if (calls.some(call => call.path.endsWith('start'))) {
          data.state = readyPolls++ === 0 ? 'preparing' : 'ready';
          if (uploaded) {
            data.imageId = options.rollback ? 'previous-image' : options.imageId;
            data.version = options.rollback ? '0.1.0' : '0.2.0';
          }
        }
      }
      return {ok: status === 200, status, json: async () => data};
    },
    XMLHttpRequest: class {
      constructor() { xhr = this; this.upload = {}; this.headers = {}; }
      open(method, path) { this.method = method; this.path = path; }
      setRequestHeader(key, value) { this.headers[key] = value; }
      send(file) {
        this.file = file;
        uploaded = true;
        queueMicrotask(() => {
          this.upload.onprogress({lengthComputable: true, loaded: file.size, total: file.size});
          this.status = options.uploadError ? 400 : 200;
          this.responseText = JSON.stringify(options.uploadError ? {error: 'Image digest mismatch'} : {state: 'success'});
          this.onload();
        });
      }
      abort() { this.onabort(); }
    }
  };
  vm.runInNewContext(script, context);
  element('password').value = options.password || 'test-password';
  return {
    element, calls, get xhr() { return xhr; },
    async select(bytes) {
      element('firmware').files = [{name: 'firmware.bin', size: bytes.length,
        slice: (start, end) => ({arrayBuffer: async () => Uint8Array.from(bytes.subarray(start, end)).buffer})}];
      await element('firmware').onchange();
    }
  };
}

(async () => {
  const binary = process.argv[2] ? fs.readFileSync(process.argv[2]) : fixture();
  const imageId = binary.subarray(176, 208).toString('hex');
  const h = harness({imageId});
  assert.equal(h.element('install').disabled, true);
  await h.select(binary);
  assert.equal(h.element('install').disabled, true); // Requires a controller check.
  await h.element('check').onclick();
  assert.equal(h.element('install').disabled, false);
  await h.element('install').onclick();
  assert.match(h.element('status').textContent, /Startup check complete/);
  assert.equal(h.xhr.file.size, binary.length);
  assert.equal(h.xhr.headers['X-OTA-Token'], 'session-token');
  assert.equal(h.xhr.headers['Content-Type'], 'application/octet-stream');
  assert.equal(h.xhr.headers['X-Blinds-OTA'], '1');
  assert.equal(h.xhr.headers.Authorization, 'Basic ' + Buffer.from('admin:test-password').toString('base64'));
  assert.equal(h.calls.find(c => c.path.endsWith('start')).headers['X-Firmware-Size'], String(binary.length));
  assert(h.calls.every(c => c.credentials === 'omit' && c.cache === 'no-store'));
  assert.equal(h.element('password').disabled, false);

  const password = 'pässword-' + 'x'.repeat(40);
  const custom = harness({imageId, password});
  await custom.select(binary); await custom.element('check').onclick();
  await custom.element('install').onclick();
  assert.equal(custom.xhr.headers.Authorization,
    'Basic ' + Buffer.from('admin:' + password, 'utf8').toString('base64'));

  for (const offset of [0, 12, 13, 23, 32, 288, 296, 300, 316]) {
    const invalid = Buffer.from(binary); invalid[offset] ^= 0xff;
    await h.select(invalid);
    assert.equal(h.element('install').disabled, true);
  }
  await h.select(binary.subarray(0, 415));
  assert.equal(h.element('install').disabled, true);

  const denied = harness({badPassword: true});
  await denied.select(binary);
  await denied.element('check').onclick();
  assert.equal(denied.element('install').disabled, true);
  assert.match(denied.element('status').textContent, /Incorrect OTA password/);

  const failed = harness({uploadError: true});
  await failed.select(binary); await failed.element('check').onclick();
  await failed.element('install').onclick();
  assert.match(failed.element('status').textContent, /Image digest mismatch/);
  assert(failed.calls.some(c => c.path.endsWith('cancel')));
  assert.equal(failed.element('cancel').disabled, true);

  const reverted = harness({rollback: true});
  await reverted.select(binary); await reverted.element('check').onclick();
  await reverted.element('install').onclick();
  assert.match(reverted.element('status').textContent, /may have rolled back/);
  console.log('OTA UI metadata, credentials, prepare/upload, failure cleanup, and rollback checks passed.');
})().catch(error => { console.error(error); process.exitCode = 1; });
