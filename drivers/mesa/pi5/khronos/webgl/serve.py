# WebGL CTS test server: serves the Khronos WebGL sdk/tests tree, receives the harness's /start and /finish
# POSTs (webgl-conformance-tests.html?run=1&postResults=1), writes the result text, and exits after /finish.
# Also /probe: a page that posts the WebGL renderer strings to /finish (checks that the browser uses our GPU).
# Failed subtests: the served harness page posts each failing subtest (page URL + message) to /fail, written
# line by line to <result file>.fails (the CTS files on disk stay unchanged).
# Usage: python3 -I serve.py <sdk/tests dir> <port> <result file>
import http.server, os, sys, threading
root, port, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
PROBE = b"""<!DOCTYPE html><script>
var r = [];
for (const v of ['webgl', 'webgl2']) {
  const c = document.createElement('canvas'); var why = '';
  c.addEventListener('webglcontextcreationerror', e => { why = e.statusMessage; });
  const gl = c.getContext(v);
  if (!gl) { r.push(v + ': no context: ' + why); continue; }
  const e = gl.getExtension('WEBGL_debug_renderer_info');
  r.push(v + ': ' + gl.getParameter(gl.VERSION) + ' | ' + (e ? gl.getParameter(e.UNMASKED_VENDOR_WEBGL) + ' | ' + gl.getParameter(e.UNMASKED_RENDERER_WEBGL) : 'no debug_renderer_info'));
  r.push(v + ' extensions: ' + gl.getSupportedExtensions().join(' '));
}
var x = new XMLHttpRequest(); x.open('POST', '/finish'); x.send(r.join('\\n'));
</script>"""
HOOK_AT = b"Reporter.prototype.addResult = function(url, msg, success, skipped) {"
HOOK = b" if (!success && !skipped) { var fx = new XMLHttpRequest(); fx.open('POST', '/fail'); fx.send(url + '\\t' + msg); }"
class H(http.server.SimpleHTTPRequestHandler):
    def __init__(s, *a, **k): super().__init__(*a, directory=root, **k)
    def log_message(s, *a): pass
    def do_GET(s):
        if s.path.startswith('/probe'):
            s.send_response(200); s.send_header('Content-Type', 'text/html'); s.end_headers(); s.wfile.write(PROBE); return
        if s.path.startswith('/webgl-conformance-tests.html'):
            b = open(os.path.join(root, 'webgl-conformance-tests.html'), 'rb').read().replace(HOOK_AT, HOOK_AT + HOOK, 1)
            s.send_response(200); s.send_header('Content-Type', 'text/html'); s.end_headers(); s.wfile.write(b); return
        super().do_GET()
    def do_POST(s):
        n = int(s.headers.get('Content-Length') or 0); body = s.rfile.read(n) if n else b''
        s.send_response(200); s.end_headers()
        if s.path == '/fail':
            with open(out + '.fails', 'ab') as f: f.write(body.replace(b'\n', b' ') + b'\n')
        if s.path == '/finish':
            open(out, 'wb').write(body); threading.Thread(target=srv.shutdown).start()
srv = http.server.ThreadingHTTPServer(('127.0.0.1', port), H)
srv.serve_forever()
