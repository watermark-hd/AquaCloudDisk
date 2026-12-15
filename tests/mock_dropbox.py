# 試験用：Dropbox API の応答をまねるローカルサーバー（本物とは通信しない）
# 故障の模擬：第 4 引数に JSON ファイルを渡すと、要求のたびに読む（試験の途中で書き換えられる）
#   {"drop_down":N} 応答の本文を N バイト送るごとに切る  {"drop_up":N} 受信が N バイトを超えた要求を、合わせて times 回切る
#   {"lose":"/2/...","times":K} 処理は済ませ、応答を返さずに切る（K 回）  {"norange":1} 範囲指定を無視する
#   {"fail":"/2/...","code":503,"times":K} K 回だけエラーを返す  {"down":1} 中身のやり取りをすべて切る  {"space":N} 空き容量
#   {"fast":1} 速度を抑えない
# CONNECT プロキシとして待ち受け、試験用 CA の証明書で TLS を受ける。使い方は tests/ui_test.sh
import hashlib, json, socket, ssl, sys, threading, time
B = 4 << 20
sessions = {}                  # 分割送信の途中の内容
revs = {}                      # 小文字パス -> 版（書き込むたびに変わる）
used = {}                      # 故障を起こした回数
store = {}                     # 小文字パス -> (表示パス, 内容)。内容 None はフォルダ
lock = threading.Lock()
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(sys.argv[2], sys.argv[3])
ctx.options &= ~ssl.OP_CIPHER_SERVER_PREFERENCE   # 本物と同じく、アプリが優先する ChaCha20 を選ぶ（AES は G4 では約 19 倍遅い）

def faults():
    try:
        with open(sys.argv[4]) as f: t = f.read()
        if used.get('t') != t: used.clear(); used['t'] = t
        return json.loads(t)
    except (IndexError, OSError, ValueError): return {}

def once(f, key):
    """times 回までなら真"""
    used[key] = used.get(key, 0) + 1
    return used[key] <= f.get('times', 1)

def put(a, body):
    """同名の扱いを決めて保存する"""
    p = a['path']
    if p.lower() in store:
        if a['mode'] == 'overwrite':
            if store[p.lower()][1] is None: return 409, {'error_summary': 'path/conflict/folder/'}, None
        elif not a['autorename']: return 409, {'error_summary': 'path/conflict/file/'}, None
        else: d, n = p.rsplit('/', 1); s, e = (n.rsplit('.', 1) + [''])[:2]; p = '%s/%s (1).%s' % (d, s, e)
    store[p.lower()] = (p, body); revs['n'] = revs.get('n', 0) + 1; revs[p.lower()] = 'rev%09d' % revs['n']; return 200, meta(p), None

def meta(p):
    disp, data = store[p.lower()]
    m = {'name': disp.rsplit('/', 1)[1], 'path_display': disp}
    if data is None: return dict(m, **{'.tag': 'folder'})
    h = hashlib.sha256(b''.join(hashlib.sha256(data[i:i+B]).digest() for i in range(0, len(data), B))).hexdigest()
    return dict(m, **{'.tag': 'file', 'size': len(data), 'rev': revs[p.lower()], 'content_hash': h, 'server_modified': '2026-12-12T10:30:13Z'})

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
        if ep == '/2/files/delete_v2':
            if p.lower() not in store: return 409, {'error_summary': 'path_lookup/not_found/'}, None
            if 'parent_rev' not in a or revs.get(p.lower()) != a['parent_rev']: return 409, {'error_summary': 'path_write/conflict/file/'}, None
            m = meta(p); del store[p.lower()]; return 200, {'metadata': m}, None
        if ep == '/2/users/get_space_usage':
            return 200, {'used': 1000, 'allocation': {'.tag': 'individual', 'allocated': 1000 + faults().get('space', 1 << 40)}}, None
        if ep == '/2/files/upload':
            return put(a, body)
        if ep == '/2/files/upload_session/start':
            sid = 'sid%d' % (len(sessions) + 1); sessions[sid] = bytearray(); return 200, {'session_id': sid}, None
        if ep == '/2/files/upload_session/append_v2':
            s = sessions[a['cursor']['session_id']]
            if a['cursor']['offset'] != len(s):
                return 409, {'error_summary': 'incorrect_offset/', 'error': {'.tag': 'incorrect_offset', 'correct_offset': len(s)}}, None
            if len(body) > 150 << 20: return 400, {'error_summary': 'size'}, None
            s += body; return 200, None, None
        if ep == '/2/files/upload_session/finish':
            s = sessions.get(a['cursor']['session_id'])
            if s is None: return 409, {'error_summary': 'lookup_failed/not_found/'}, None
            if a['cursor']['offset'] != len(s): return 409, {'error_summary': 'lookup_failed/incorrect_offset/'}, None
            r = put(a['commit'], s)
            if r[0] == 200: del sessions[a['cursor']['session_id']]
            return r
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
            F = faults(); slow = not F.get('fast')
            if F.get('down') and ep.startswith(('/2/files/upload', '/2/files/download')): return s.close()
            left = int(h.get('content-length', 0)); parts = []; got = 0
            while left:                       # 進捗と中止を試せるよう、約 8 MB/秒に抑える
                x = f.read(min(left, 262144))
                if not x: return
                parts.append(x); left -= len(x); got += len(x)
                if F.get('drop_up') and got >= F['drop_up'] and once(F, 'drop_up'): print('切断（受信）', ep, got, flush=True); return s.close()
                if slow and len(x) == 262144: time.sleep(0.03)
            body = b''.join(parts)
            arg = json.loads(h['dropbox-api-arg'] if 'dropbox-api-arg' in h else body or b'null') or {}
            if F.get('fail') == ep and once(F, 'fail'): st, j, data = F['code'], {'error_summary': 'test'}, None
            else: st, j, data = api(ep, arg, body)
            del body, parts
            if F.get('lose') == ep and once(F, 'lose'): print('応答を捨てる', ep, st, flush=True); return s.close()
            if F.get('log'): print(ep, h.get('content-length'), h.get('range', ''), st, flush=True)
            extra = ''; start = 0
            if data is not None and 'range' in h and not F.get('norange'):
                start = int(h['range'][6:-1]); st = 206; extra = 'Content-Range: bytes %d-%d/%d\r\n' % (start, len(data) - 1, len(data))
            js = json.dumps(j); out = data if data is not None else js.encode()
            end = len(out)
            s.sendall(('HTTP/1.1 %d X\r\nContent-Length: %d\r\n%s%s\r\n' % (st, end - start, extra,
                       'Dropbox-API-Result: %s\r\n' % js if data is not None else '')).encode())
            if data is not None and F.get('drop_down'): end = min(end, start + F['drop_down'])
            for i in range(start, end, 262144):
                s.sendall(memoryview(out)[i:min(i+262144, end)])
                if slow: time.sleep(0.02)
            if end < len(out): print('切断（送信）', start, end, flush=True); return s.close()
    except (OSError, ssl.SSLError): pass

srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(('127.0.0.1', int(sys.argv[1]))); srv.listen(8)
while True:
    c, _ = srv.accept(); threading.Thread(target=serve, args=(c,), daemon=True).start()
