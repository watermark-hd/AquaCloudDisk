# 試験用：Dropbox API の応答をまねるローカルサーバー（本物とは通信しない）
# CONNECT プロキシとして待ち受け、試験用 CA の証明書で TLS を受ける。使い方は tests/ui_test.sh
import hashlib, json, socket, ssl, sys, threading, time
B = 4 << 20
store = {}                     # 小文字パス -> (表示パス, 内容)。内容 None はフォルダ
lock = threading.Lock()
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(sys.argv[2], sys.argv[3])

def meta(p):
    disp, data = store[p.lower()]
    m = {'name': disp.rsplit('/', 1)[1], 'path_display': disp}
    if data is None: return dict(m, **{'.tag': 'folder'})
    h = hashlib.sha256(b''.join(hashlib.sha256(data[i:i+B]).digest() for i in range(0, len(data), B))).hexdigest()
    return dict(m, **{'.tag': 'file', 'size': len(data), 'content_hash': h, 'server_modified': '2026-12-12T10:30:13Z'})

def api(ep, a, body):
    """(状態, JSON, 本文) を返す"""
    p = a.get('path', '')
    with lock:
        if ep == '/2/files/list_folder':
            if p and p.lower() not in store: return 409, {'error_summary': 'path/not_found/'}, None
            return 200, {'entries': [meta(k) for k in store if k.rsplit('/', 1)[0] == p.lower()], 'has_more': False, 'cursor': 'x'}, None
        if ep == '/2/files/get_metadata':
            return (200, meta(p), None) if p.lower() in store else (409, {'error_summary': 'path/not_found/'}, None)
        if ep == '/2/files/create_folder_v2':
            if p.lower() in store: return 409, {'error_summary': 'path/conflict/folder/'}, None
            store[p.lower()] = (p, None); return 200, {'metadata': meta(p)}, None
        if ep == '/2/files/upload':
            if p.lower() in store:
                if a['mode'] == 'overwrite':
                    if store[p.lower()][1] is None: return 409, {'error_summary': 'path/conflict/folder/'}, None
                elif not a['autorename']: return 409, {'error_summary': 'path/conflict/file/'}, None
                else: d, n = p.rsplit('/', 1); s, e = (n.rsplit('.', 1) + [''])[:2]; p = '%s/%s (1).%s' % (d, s, e)
            store[p.lower()] = (p, body); return 200, meta(p), None
        if ep == '/2/files/download':
            return 200, meta(p), store[p.lower()][1]
    return 400, {'error_summary': 'unknown'}, None

def serve(c):
    try:
        req = b''
        while b'\r\n\r\n' not in req: req += c.recv(4096)
        c.sendall(b'HTTP/1.1 200 OK\r\n\r\n')
        s = ctx.wrap_socket(c, server_side=True); f = s.makefile('rb')
        while True:
            line = f.readline()
            if not line: return
            ep = line.split()[1].decode(); h = {}
            while True:
                l = f.readline().strip()
                if not l: break
                k, v = l.decode().split(':', 1); h[k.lower()] = v.strip()
            left = int(h.get('content-length', 0)); parts = []
            while left:                       # 進捗と中止を試せるよう、約 8 MB/秒に抑える
                x = f.read(min(left, 262144))
                if not x: return
                parts.append(x); left -= len(x)
                if len(x) == 262144: time.sleep(0.03)
            body = b''.join(parts)
            arg = json.loads(h['dropbox-api-arg'] if 'dropbox-api-arg' in h else body or b'null') or {}
            st, j, data = api(ep, arg, body)
            js = json.dumps(j); out = data if data is not None else js.encode()
            s.sendall(('HTTP/1.1 %d X\r\nContent-Length: %d\r\n%s\r\n' % (st, len(out),
                       'Dropbox-API-Result: %s\r\n' % js if data is not None else '')).encode())
            for i in range(0, len(out), 262144): s.sendall(out[i:i+262144]); time.sleep(0.02)
    except (OSError, ssl.SSLError): pass

srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(('127.0.0.1', int(sys.argv[1]))); srv.listen(8)
while True:
    c, _ = srv.accept(); threading.Thread(target=serve, args=(c,), daemon=True).start()
