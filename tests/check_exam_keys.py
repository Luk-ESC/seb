#!/usr/bin/env python3
"""Exercise the actual CLI and HTTP request headers against a local test server."""
import hashlib
import http.server
import json
import os
from pathlib import Path
import plistlib
import queue
import subprocess
import sys
import tempfile
import threading

binary = Path(sys.argv[1]).resolve()
env = dict(os.environ, QT_QPA_PLATFORM='offscreen', QT_STYLE_OVERRIDE='Fusion',
           QT_QUICK_BACKEND='software', QTWEBENGINE_CHROMIUM_FLAGS='--disable-gpu')
key = '0123456789abcdef' * 4

def command(*args):
    return subprocess.run([str(binary), *map(str, args)], env=env,
                          capture_output=True, text=True, timeout=20)

def printed(*args):
    result = command('--print-exam-keys', *args)
    assert result.returncode == 0, (result.returncode, result.stderr)
    return json.loads(result.stdout)

with tempfile.TemporaryDirectory(prefix='seb-key-check-') as tmp:
    tmp = Path(tmp)
    xml = tmp / 'school.seb'
    xml.write_bytes(plistlib.dumps({'startURL': 'https://example.org/exam?attempt=1#question2',
                                   'sendBrowserExamKey': True, 'examKeySalt': bytes(range(32))}))
    original = printed('--config', xml)
    assert len(original['browserExamKey']) == 64
    assert original == printed('--config', xml), 'Keys changed between identical launches'
    selected = printed('--browser-exam-key', key.upper(), '--config', xml)
    assert selected['browserExamKey'] == key
    assert selected['configurationKey'] == original['configurationKey']
    url = 'https://example.org/exam?attempt=1'
    assert selected['requestHash'] == hashlib.sha256((url + key).encode()).hexdigest()
    assert selected['configurationKeyHash'] == hashlib.sha256(
        (url + selected['configurationKey']).encode()).hexdigest()
    assert selected['sendBrowserExamKey'] is True
    assert selected['sendConfigurationKey'] is True
    assert printed('--menu-lockdown', '--config', xml)['browserExamKey'] == original['browserExamKey']
    print('PASS: XML .seb loading, deterministic native keys, normalized override, URL-bound hashes, read-only key inspection')

    # Fixed SEB-JSON vector: mixed-case keys, nested dictionaries, metadata,
    # empty dictionaries, binary data and literal backslashes. Expected bytes
    # follow SEB's format, independently of the client's JSON serializer.
    canonical_config = tmp / 'canonical.seb'
    canonical_data = {
        'URLFilterRules': [{'regex': r'\.example', 'Active': True}],
        'allowQuit': True, 'originatorVersion': 'ignored metadata',
        'empty': {}, 'nested': {'Zebra': False, 'alpha': 3}, 'data': b'abc',
    }
    canonical_config.write_bytes(plistlib.dumps(canonical_data))
    canonical_bytes = (r'{"allowQuit":true,"data":"YWJj","nested":{"alpha":3,"Zebra":false},'
                       r'"URLFilterRules":[{"Active":true,"regex":"\.example"}]}').encode()
    expected_key = hashlib.sha256(canonical_bytes).hexdigest()
    assert printed('--config', canonical_config)['configurationKey'] == expected_key
    canonical_data.pop('originatorVersion')
    canonical_config.write_bytes(plistlib.dumps(canonical_data))
    assert printed('--config', canonical_config)['configurationKey'] == expected_key
    print('PASS: SEB canonical Config Key ordering, metadata exclusion, nested values, binary data and backslashes')

    for bad in ('', 'a' * 63, 'a' * 65, 'g' * 64, '0x' + key):
        result = command('--browser-exam-key', bad, '--print-exam-keys')
        assert result.returncode == 2, (bad, result.stdout, result.stderr)
        assert '64 hexadecimal' in result.stderr
    print('PASS: malformed keys rejected')

    for enabled in (True, False):
        requests = queue.Queue()
        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                requests.put((self.path, dict(self.headers)))
                body = b'<!doctype html><title>Local SEB header check</title>OK'
                self.send_response(200)
                self.send_header('Content-Type', 'text/html')
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            def log_message(self, *_):
                pass
        server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        url = f'http://127.0.0.1:{server.server_port}/exam?attempt=1'
        config = tmp / 'network.json'
        config.write_text(json.dumps({'browser': {
            'startUrl': url + '#question2',
            'sendBrowserExamKey': enabled, 'sendConfigurationKey': enabled,
            'filter': {'processMainRequests': False, 'processContentRequests': False},
            'mainWindow': {'fullScreenMode': False, 'alwaysOnTop': False}},
            'security': {'allowTermination': True}}))
        diagnostics = printed('--config', config, '--browser-exam-key', key)
        with (tmp / 'browser.log').open('w+') as log:
            process = subprocess.Popen([str(binary), '--windowed', '--browser-exam-key', key,
                                        '--config', str(config)], env=env, stdout=log, stderr=log)
            try:
                try:
                    path, headers = requests.get(timeout=20)
                except queue.Empty:
                    log.seek(0)
                    raise AssertionError(f'No HTTP request; exit={process.poll()}; log={log.read()}')
                headers = {name.lower(): value for name, value in headers.items()}
                assert path == '/exam?attempt=1', path
                if enabled:
                    assert headers['x-safeexambrowser-requesthash'] == hashlib.sha256((url + key).encode()).hexdigest()
                    assert headers['x-safeexambrowser-configkeyhash'] == hashlib.sha256(
                        (url + diagnostics['configurationKey']).encode()).hexdigest()
                else:
                    assert 'x-safeexambrowser-requesthash' not in headers
                    assert 'x-safeexambrowser-configkeyhash' not in headers
            finally:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
                server.shutdown()
                server.server_close()
        print(f'PASS: actual WebEngine HTTP headers with sendBrowserExamKey={enabled}')
