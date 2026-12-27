#!/usr/bin/env python3
"""Tests of the card as context server: the card's own code (sim.cc) and the program of the computer against each other, without a card.
    test.py [folder for the build]"""
import json, os, queue, shutil, socket, subprocess, sys, tempfile, threading, time, urllib.error, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + '/..')
import anet_context as c

bad = []


def check(what, ok, more=''):
    print(('  ok    ' if ok else '  WRONG ') + what + ('' if ok else f'   {more}'))
    if not ok: bad.append(what)


class Sim:
    """The card: `keys` answers its questions as the owner would."""
    def __init__(self, build, folder, port):
        env = dict(os.environ, TZ='Asia/Shanghai'); self.p = subprocess.Popen([build + '/sim', folder, str(port)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=env, bufsize=1); self.port = port; self.asked, self.keys, self.back = [], [], queue.Queue(); self.lock = threading.Lock()
        self.tty = self.p.stdout.readline().split()[1]; threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for s in self.p.stdout:
            s = s.strip()
            if s.startswith('ask '):
                self.asked.append(s[4:].split('|'))
                if self.keys: k = self.keys.pop(0); k and threading.Timer(.15, lambda k=k: self.p.stdin.write(k + '\n')).start()
            else: self.back.put(s)

    def do(self, line):
        while not self.back.empty(): self.back.get()
        self.p.stdin.write(line + '\n'); out = []
        while (s := self.back.get(timeout=5)) != 'ok': out.append(s)
        return '\n'.join(out)

    def end(self): self.p.stdin.write('quit\n'); self.p.wait(5)


def text(r): return r['content'][0]['text']


def failure(f, *a, **k):
    try: f(*a, **k); return ''
    except (c.CardError, OSError) as e: return str(e)


def vectors(build):
    print('Noise')
    for v in json.load(open(HERE + '/noise_vectors.json'))['vectors']:
        h = bytes.fromhex; ik = '_IK_' in v['protocol_name']; m = v['messages']
        a = [build + '/noise', 'IK' if ik else 'XXpsk3', v['init_prologue'], '-' if ik else v['init_psks'][0], v['init_static'], v['init_ephemeral'], v['resp_static'], v['resp_ephemeral'], v['handshake_hash']] + [x for q in m for x in (q['payload'], q['ciphertext'])]
        check(f'{v["protocol_name"]}: the card', subprocess.run(a, capture_output=True).returncode == 0)
        n = c.Noise('IK' if ik else 'XXpsk3', h(v['init_prologue']), h(v['init_static']), rs=h(v['init_remote_static']) if ik else None, psk=None if ik else h(v['init_psks'][0]), e=h(v['init_ephemeral'])); good, keys, count = True, None, [0, 0]
        for i, q in enumerate(m):
            if n.step < len(n.steps): good &= (n.write(h(q['payload'])).hex() == q['ciphertext']) if i % 2 == 0 else (n.read(h(q['ciphertext'])).hex() == q['payload'])
            else: keys = keys or n.split(); good &= c.seal(keys[i % 2], count[i % 2], b'', h(q['payload'])).hex() == q['ciphertext'] and c.unseal(keys[i % 2], count[i % 2], b'', h(q['ciphertext'])).hex() == q['payload']; count[i % 2] += 1
        check(f'{v["protocol_name"]}: the computer', good and n.h.hex() == v['handshake_hash'])


def main(build):
    vectors(build); work = tempfile.mkdtemp(prefix='ctx-'); sim = Sim(build, work + '/card', 7391); logs = []
    def card(app, home='pc', **k): return c.Card(sim.tty, app, log=logs.append, notes=c.Notes(work + '/' + home), **k)
    try:
        print('One consent for a computer, over the cable')
        a = card('Claude Code'); sim.keys = ['no']; check('no: nothing goes out', 'said no' in failure(a.tool, 'context_start', {'project': 'demo'}) and len(sim.asked) == 1); check('... and it is not asked again for ten minutes', 'a moment ago' in failure(a.tool, 'context_start', {}) and len(sim.asked) == 1); sim.do('later 700000')
        sim.keys = ['yes always']; r = a.tool('context_start', {'project': 'demo'}); check('one key press, then the answer', not r['isError'] and 'Nothing is recorded yet' in text(r) and sim.asked[1][:3] == ['0', sim.asked[0][1], 'Claude Code'], (r, sim.asked)); n = len(sim.asked)
        p = card('Codex'); q = card('Cursor'); check('every other program on it works without a question', not p.tool('context_list', {})['isError'] and not q.tool('context_search', {'question': 'x'})['isError'] and len(sim.asked) == n)
        print('Writing')
        w = dict(text='The screen stays at the top of the card', why='moving it means a new housing', kind='choice', project='demo'); r = a.tool('context_remember', w); check('kept without a question', 'Remembered (#' in text(r) and len(sim.asked) == n, r)
        p.tool('context_remember', dict(text='Mother has an appointment for her heart', kind='person', sens='private')); a.tool('context_remember', dict(text='The code of the safe is with the notary', kind='fact', sens='sealed')); a.tool('context_remember', dict(text='The tolerance of the housing is not measured yet', kind='thread', project='demo')); a.tool('context_remember', dict(text='喜欢克制的文案，不用感叹号', kind='like'))
        r = text(a.tool('context_start', {'project': 'DEMO'})); check('the page of a project', all(x in r for x in ('This project', 'stays at the top', 'why: moving it', 'tool Claude Code', 'Open threads', 'tolerance', '感叹号', 'Projects on the card: demo')), r)
        check('private and sealed ones are not given, nor named', 'heart' not in r and 'notary' not in r and 'Nothing on the card' in text(a.tool('context_search', {'question': 'heart appointment'})))
        r = text(a.tool('context_list', {})); num = [int(l.rsplit('#', 1)[1].split(']')[0].split(',')[0]) for l in r.splitlines() if 'stays at the top' in l][0]; check('a private one cannot be touched either', 'no such memory' in text(a.tool('context_forget', {'id': num + 1})))
        sim.do('private 0 1'); r = text(p.tool('context_list', {})); check('private ones for this computer, switched on at the card: given; sealed ones never', 'heart' in r and 'notary' not in r, r); sim.do('private 0 0'); check('... switched off: at once', 'heart' not in text(p.tool('context_list', {})))
        r = p.tool('context_remember', dict(text='The screen moves to the middle', why='the thumb covers it', kind='choice', project='demo', id=num)); check('what came from a program a program may change', 'in place of' in text(r) and len(sim.asked) == n, r)
        h = int(sim.do('hand My father taught me to solder').split()[1]); sim.keys = ['no']; r = a.tool('context_forget', {'id': h}); check('what did not is asked for, with the text', len(sim.asked) == n + 1 and sim.asked[-1][0] == '1' and 'solder' in sim.asked[-1][3] and r['isError'], r); check('... and after a no left alone', 'said no' in text(a.tool('context_forget', {'id': h})) and len(sim.asked) == n + 1 and 'solder' in text(a.tool('context_list', {}))); sim.do('later 700000')
        ask1 = lambda t: json.loads(a.ask(json.dumps(dict(jsonrpc='2.0', id=1, method='tools/call', params=dict(name='context_remember', arguments=dict(text=t, kind='fact', id=h), _meta=c.meta('Claude Code'))))))['result']
        ask1('My father taught me to weld'); sim.do('yes'); r = ask1('My father taught me nothing'); check('leave for one change is not leave for another', r.get('_meta') and 'solder' in text(a.tool('context_list', {})), r); sim.do('no'); sim.do('later 700000'); sim.keys = ['yes']; r = a.tool('context_remember', dict(text='My father taught me to weld', kind='event', id=h)); check('a yes is for what was shown', 'in place of' in text(r) and '->' in sim.asked[-1][3], r)
        check('too long a text is refused', 'at most 480' in text(a.tool('context_remember', dict(text='x' * 500, kind='fact'))) and 'Too long' in failure(a.tool, 'context_remember', dict(text='x' * 2500, kind='fact')))
        long = [a.tool('context_remember', dict(text=f'Fact number {i} about {"abcdefghij"[i % 10] * 9} {i * 7919}', kind='fact')) for i in range(60)]; r = text(a.tool('context_list', {})); check('a long list comes in parts', 'after=' in r and r.count(', #') == 40 and 'That is all' in text(a.tool('context_list', {'after': int(r.rsplit('after=', 1)[1].split('.')[0])})), r[-300:])
        r = sim.do('uses'); check('the list of uses names computer, program and what was done, not the question', '|Codex|r|' in r and '|Claude Code|w|' in r and '|Codex|c|' in r and 'solder' not in r and r.startswith('use '), r); check('the mark is shown while it is read', 'reading=1' in sim.do('who')); sim.do('later 5000'); check('... and goes', 'reading=0' in sim.do('who'))
        print('Settings, time, restart, removal')
        n = len(sim.asked); sim.do('off'); check('master switch off: nothing, and it says why', 'switched this off' in failure(a.tool, 'context_start', {})); sim.do('on'); sim.do('usb 2'); check('cable off: nothing over the cable', 'switched this off' in failure(p.tool, 'context_start', {})); sim.do('usb 0'); check('on again, without a question', not a.tool('context_start', {})['isError'] and len(sim.asked) == n)
        b = card('Codex', 'second'); sim.keys = ['yes day']; b.tool('context_start', {}); check('a second computer is asked for by itself', len(sim.asked) == n + 1); d = card('Claude Code', 'third'); sim.keys = ['yes once']; d.tool('context_start', {}); d.tool('context_list', {}); check('"once" holds for the connection', len(sim.asked) == n + 2); d.drop(); sim.keys = ['no']; check('... and no longer', 'said no' in failure(d.tool, 'context_start', {}) and len(sim.asked) == n + 3)
        check('today lasts some hours', 'more minutes' in text(b.tool('card_status', {}))); sim.do('later 86400000'); sim.keys = ['no']; check('... and ends at midnight', 'said no' in failure(b.tool, 'context_start', {})); check('always goes on', 'until the owner removes it' in text(a.tool('card_status', {})))
        sim.do('later 700000'); sim.keys = ['yes day']; b.tool('context_start', {}); n = len(sim.asked); sim.end(); sim = Sim(build, work + '/card', 7391)
        for x in (a, b, p, q): x.want = sim.tty
        check('always outlives a restart', not a.tool('context_start', {})['isError'] and not sim.asked); check('the list of uses too', '|Claude Code|' in sim.do('uses')); sim.keys = ['no']; check('today does not', 'said no' in failure(b.tool, 'context_start', {}) and len(sim.asked) == 1)
        sim.do('remove 0'); check('a removed computer is out at once', 'who 0' in sim.do('who')); sim.keys = ['no']; check('... and asks anew', 'said no' in failure(p.tool, 'context_start', {}) and len(sim.asked) == 2); sim.do('later 700000')
        sim.do('usb 1'); a.tool('context_start', {}); b.tool('context_start', {}); check('"let every computer in": no question at all', len(sim.asked) == 2 and 'who 2' in sim.do('who'), sim.do('who')); k = c.Card('/nowhere', 'Codex', log=logs.append, notes=b.notes, net=True); k.notes.cards[next(iter(k.notes.cards))].update(address='127.0.0.1', at=7391); check('... but over the cable only', 'not here' in failure(k.tool, 'context_start', {}))
        sim.do('usb 0'); check('switched back: those are out', 'who 0' in sim.do('who')); sim.keys = ['no']; check('... at once', 'said no' in failure(a.tool, 'context_start', {})); sim.do('later 700000')
        two = [card('One'), card('Two')]; n = len(sim.asked); sim.keys = ['yes always']; got = []; ts = [threading.Thread(target=lambda x=x: got.append(x.tool('context_start', {})['isError'])) for x in two]; [t.start() for t in ts]; [t.join() for t in ts]; check('two programs started together: one question', got == [False, False] and len(sim.asked) == n + 1, (got, sim.asked[n:]))
        print('Over the network')
        net = c.Net('127.0.0.1', 7391); nk = c.Card('/nowhere', 'Claude Code', log=logs.append, notes=c.Notes(work + '/other'), net=True)
        check('no pairing without a code', 'no code' in failure(nk.pair, net, 'ABCD')); code = sim.do('code').split()[1]; check('a wrong code fails', 'not right' in failure(nk.pair, net, code[:-1] + ('0' if code[-1] != '0' else '1'))); check('... and used the code up', 'no code' in failure(nk.pair, net, code))
        code = sim.do('code').split()[1]; sim.do('later 200000'); check('an old code fails', 'no code' in failure(nk.pair, net, code)); sim.do('later 60000')
        code = sim.do('code').split()[1]; sim.keys = ['yes always']; nk.pair(net, '-'.join(code[i:i + 4] for i in range(0, 16, 4)).lower(), 'Other laptop'); r = text(nk.tool('context_list', {})); check('the right code pairs; the answer comes over the network', nk.link.kind == 'network' and 'Fact number' in r, r[:200]); nk.drop(); check('the number is shown for a pairing without cable', any(sim.asked[-1][4] in l for l in logs)); check('the address is remembered', 'may read and add' in text(nk.tool('card_status', {})))
        frame = b'\x04' + nk.sid + c.struct.pack('<Q', nk.count + 1); f = frame + c.seal(nk.keys[0], nk.count + 1, frame, b'{}'); first = list(iter_one(net, f)); again = list(iter_one(net, f)); check('a repeated frame is refused', first[0][0] == 0x84 and again[0] == b'\xee\x03', (first, again)); wrong = bytearray(f); wrong[-1] ^= 1; check('a changed frame is refused', list(iter_one(net, bytes(wrong)))[0] == b'\xee\x03')
        spy = c.Card('/nowhere', 'Spy', log=logs.append, notes=c.Notes(work + '/spy')); spy.notes.d['cards'] = dict(nk.notes.cards); check('an unknown computer gets nothing', 'not here' in failure(spy.ask, '{}'))
        def fuzz(k):
            f = os.urandom(k % 300); return f if not f or f[0] != 0xEE else f[1:]
        check('nonsense is refused, the card goes on', all(list(iter_one(net, fuzz(k) or b'\x07'))[0][0] == 0xEE for k in range(1, 200)) and 'memories' in text(q.tool('card_status', {})))
        heads = [b'GET /mcp HTTP/1.1\r\nHost: x\r\n\r\n', b'POST /ctx HTTP/1.1\r\n\r\n', b'POST /mcp HTTP/1.1\r\nContent-Length: 5\r\nContent-Length: 6\r\n\r\nhello', b'POST /mcp HTTP/1.1\r\nContent-Length: -5\r\n\r\n', b'POST /mcp HTTP/1.1\r\nContent-Length: 99999999999999999999\r\n\r\n', b'POST /mcp HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n', b'POST /mcp HTTP/1.1\r\nno colon\r\n\r\n', b'POST /mcp HTTP/1.1\r\nContent-Length : 5\r\n\r\nhello', b'\r\n\r\n', b'\x00\xff\r\n: \r\n\r\n'] + [os.urandom(60) + b'\r\n' + os.urandom(k) + b'\r\n\r\n' for k in range(1, 120)]
        def raw(b):
            with socket.create_connection(('127.0.0.1', 7391), 3) as k: k.sendall(b); r = k.recv(200); return r.split()[1] if r else b''
        got = [raw(h) for h in heads]; check('broken HTTP is refused', all(g in (b'400', b'405', b'413') for g in got), set(got))
        # the cable first, the network when it is gone, the cable again when it is back
        q.notes.cards[next(iter(q.notes.cards))].update(address='127.0.0.1', at=7391); real, q.want = q.want, '/nowhere'; q.drop(); q.tool('card_status', {}); k1 = q.link.kind; q.want, q.looked = real, 0; q.tool('card_status', {}); check('cable pulled out: network; plugged in: cable', (k1, q.link.kind) == ('network', 'cable'), (k1, q.link.kind))
        print('Several at once'); done = []; many = [card(f'Tool {i}', 'pc') for i in range(4)]; sim.do('later 60000')
        def run(m): done.extend('Fact number' in text(m.tool('context_list', {})) for _ in range(5))
        ts = [threading.Thread(target=run, args=(m,)) for m in many]; [t.start() for t in ts]; [t.join() for t in ts]; check('four programs on one cable, five questions each', done == [True] * 20, len(done))
        direct(sim); stdio(sim, work)
    finally: sim.end(); shutil.rmtree(work)


def iter_one(net, f):
    try: yield from net.frames(f, 3)
    except c.CardError: return


def direct(sim):
    print('Plain HTTP')
    def post(q, head=(), **h):
        d = {'Content-Type': 'application/json', 'Accept': 'application/json, text/event-stream', 'User-Agent': 'claude-code/2.1 (cli)', **dict(head)}; d = {k: v for k, v in d.items() if v is not None}
        try: r = urllib.request.urlopen(urllib.request.Request('http://127.0.0.1:7391/mcp', json.dumps(q).encode(), d)); return r.status, r.read()
        except urllib.error.HTTPError as e: return e.code, e.read()
    init = dict(jsonrpc='2.0', id=1, method='initialize', params=dict(protocolVersion='2025-06-18', capabilities={}, clientInfo=dict(name='x', version='1'))); check('off: refused', post(init)[0] == 401); sim.do('direct on'); t = sim.do('token').split()[1]; auth = {'Authorization': 'Bearer ' + t}
    s, b = post(init, auth); r = json.loads(b)['result']; check('older handshake', s == 200 and r['protocolVersion'] == '2025-06-18' and 'context_start' in r['instructions'], b)
    check('a web page is refused, whatever it knows', post(init, dict(auth, Origin='http://127.0.0.1:7391'))[0] == 403); check('another host name (DNS rebinding) is refused', post(init, dict(auth, Host='evil.example:7391'))[0] == 403); check('a form of a web page is refused', post(init, dict(auth, **{'Content-Type': 'text/plain'}))[0] == 415); check('a wrong token is refused', post(init, dict(Authorization='Bearer ' + t[:-1] + 'x'))[0] == 401)
    check('a notification: 202', post(dict(jsonrpc='2.0', method='notifications/initialized'), auth)[0] == 202)
    m = lambda method, **p: dict(jsonrpc='2.0', id='a', method=method, params=dict(p, _meta=c.meta('Test client'))); h = lambda method, **k: dict(auth, **{'MCP-Protocol-Version': c.MODERN, 'Mcp-Method': method}, **k)
    s, b = post(m('server/discover'), h('server/discover')); check('present revision: discover', s == 200 and c.MODERN in json.loads(b)['result']['supportedVersions'], b); s, b = post(m('tools/list'), h('tools/list')); check('tools as the program lists them', json.loads(b)['result']['tools'] == c.TOOLS); check('headers that do not fit', post(m('tools/list'), h('tools/call'))[0] == 400); q = m('tools/list'); q['params']['_meta']['io.modelcontextprotocol/protocolVersion'] = '2030-01-01'; s, b = post(q, dict(h('tools/list'), **{'MCP-Protocol-Version': '2030-01-01'})); check('an unknown revision is named', s == 400 and json.loads(b)['error']['code'] == -32022); check('unknown method: 404', post(m('nothing'), h('nothing'))[0] == 404)
    call = m('tools/call', name='context_start', arguments={}); hc = h('tools/call', **{'Mcp-Name': 'context_start'}); s, b = post(call, hc); check('answered: the token is the consent; private ones never', 'Records from' in text(json.loads(b)['result']) and 'heart' not in text(json.loads(b)['result']) and 'HTTP|Test client|r' in sim.do('uses'), b)
    s, b = post(m('resources/read', uri='card://context'), h('resources/read', **{'Mcp-Name': 'card://context'})); check('the same page as a resource', json.loads(b)['result']['contents'][0]['text'].startswith('Records from'), b); sim.do('off'); check('master switch off: refused', post(call, hc)[0] == 403); sim.do('on'); sim.do('direct off'); check('switched off: refused at once', post(call, hc)[0] == 401)


def tf(build):
    print('The TF card comes and goes')
    work = tempfile.mkdtemp(prefix='ctx-tf-'); sim = Sim(build, work + '/card', 7392); a = c.Card(sim.tty, 'Claude Code', log=lambda s: None, notes=c.Notes(work + '/pc')); gone = 'not in the card'
    try:
        sim.keys = ['yes always']; add = lambda t, **k: a.tool('context_remember', dict(text=t, kind='choice', project='lamp', **k)); find = lambda q: text(a.tool('context_search', {'question': q})); page = lambda: text(a.tool('context_start', {'project': 'lamp'}))
        add('The lamp gets a housing of ash wood'); check('never had one: no word about it', gone not in page())
        sim.do('tf in'); check('put in: the memories move there', 'ash wood' in find('housing of the lamp') and os.path.getsize(work + '/card/tf/LOG') > 512)
        for i in range(70): add(f'Decision {i} on part {"abcdefghij"[i % 10] * 7} with {i * 7919}')
        check('found through the index', f'with {33 * 7919}' in find(f'part ddddddd with {33 * 7919}')); sim.do('tf out'); r = find('housing of the lamp'); check('taken out: the newest part answers, and says so', 'ash wood' in r and gone in r and gone in page() and gone in text(a.tool('card_status', {})), r)
        n = int(text(add('The dimmer sits in the cable')).split('#')[1].split(')')[0]); old = [int(l.rsplit('#', 1)[1].split(']')[0].split(',')[0]) for l in text(a.tool('context_list', {})).splitlines() if 'ash wood' in l][0]; a.tool('context_forget', {'id': old})
        sim.do('tf in'); r = page(); check('back: what was added and removed meanwhile is there too', 'dimmer' in r and 'ash wood' not in r and gone not in r, r); check('... the removed one not by a search either', 'ash wood' not in find('housing of ash wood')); check('... no question for any of it', len(sim.asked) == 1)
        sim.end(); sim2 = Sim(build, work + '/card', 7392); sim2.do('tf in'); a.want = sim2.tty; r = page(); check('and after a restart', 'dimmer' in r and 'ash wood' not in r, r); check('nothing on the TF card can be read', not any(b'dimmer' in open(f'{work}/card/tf/{f}', 'rb').read() for f in os.listdir(work + '/card/tf'))); sim2.end()
    finally: a.drop(); shutil.rmtree(work, ignore_errors=True)


def copy(build):
    print('A copy in a folder')
    work = tempfile.mkdtemp(prefix='ctx-sync-'); sim = Sim(build, work + '/card', 7393); a = c.Card(sim.tty, 'Claude Code', log=lambda s: None, notes=c.Notes(work + '/pc')); d = work + '/base'; os.mkdir(d); sync = lambda **k: c.sync(a, d, **k)
    def md(n): return open(f'{d}/{n}.md', encoding='utf-8').read() if os.path.exists(f'{d}/{n}.md') else None
    try:
        sim.keys = ['yes always']; add = lambda t, **k: int(text(a.tool('context_remember', dict(dict(text=t, kind='choice', project='lamp'), **k))).split('#')[1].split(')')[0])
        one = add('The lamp gets a housing [of ash] wood, #7', why='it (really) lasts'); add('Mother sees a doctor', kind='person', sens='private', project=''); add('The safe code is with the notary', sens='sealed'); add('He drinks tea', kind='like', project=''); add('A\\b/c', project='a/b: "c"')
        for i in range(90): add(f'Fact {i} on {"abcdefghij"[i % 10] * 8} {i * 7919}', kind='fact', project='many')
        n, wrote, left = sync(); check('one file for a project, everything in it', n == 93 and wrote == 4 and '## Decisions' in md('lamp') and 'housing [of ash] wood, #7 (why: it (really) lasts)' in md('lamp') and md('many').count('- Fact') == 90 and 'tea' in md('General') and md('a-b- -c-'), (n, wrote, os.listdir(d)))
        everything = lambda: ''.join(open(d + '/' + f, encoding='utf-8').read() for f in os.listdir(d)); check('private and sealed ones are nowhere in it', 'doctor' not in everything() and 'notary' not in everything()); sim.do('private 0 1'); sync(); check('... not even when this computer may read them', 'doctor' not in everything())
        u = sim.do('uses'); check('the card notes the copy: who, and how many', '|k|' in u and '|93' in u.split('|k|')[1].split(chr(10))[0] and '|Claude Code|k|' in u, u)
        check('nothing new: nothing written', sync()[1] == 0); b = add('The dimmer sits in the cable'); check('a new one: one file', sync()[1] == 1 and 'dimmer' in md('lamp'))
        a.tool('context_forget', {'id': one}); sync(); check('what is forgotten on the card goes from the folder', 'ash' not in everything() and 'dimmer' in md('lamp')); a.tool('context_remember', dict(text='The dimmer sits in the base', kind='choice', project='lamp', id=b)); sync(); check('a changed one is changed', 'in the base' in md('lamp') and 'in the cable' not in everything())
        open(d + '/lamp.md', 'a').write('my own words\n'); add('The base is of cork'); left = sync()[2]; check('own words in a file are set aside, not lost', len(left) == 1 and 'my own words' in open(d + '/' + left[0]).read() and 'cork' in md('lamp') and 'own words' not in md('lamp'), left)
        open(d + '/garden.md', 'w').write('mine'); add('Roses at the wall', project='garden'); check('a file that was there before is left alone', sync()[2] == ['garden.md'] and md('garden') == 'mine')
        sim.do('tf in'); add('Moves to the TF card'); sync(); sim.do('tf out'); before = everything(); sync(); check('TF card out: nothing is taken away', all(x in everything() for x in ('cork', 'tea', 'Fact 3 ')))
        asked = len(sim.asked); sim.do('remove 0'); sim.keys = ['no']; check('the computer removed on the card: no copy any more', 'said no' in failure(sync)); check('no question was asked for the folder before', asked == 1)
        # by itself, after an answer
        sim.do('later 700000'); sim.keys = ['yes always']; add('Asked again'); c.folders(a, [d]); os.unlink(d + '/.anet-card.json'); shutil.rmtree(d); os.mkdir(d); c.quietly(a); check('kept up to date by itself', 'cork' in md('lamp')); add('Not yet there'); c.quietly(a); check('... at most every ten minutes', 'Not yet' not in everything())
        p = subprocess.run([sys.executable, HERE + '/../anet_context.py', 'sync', d, '--port', sim.tty, '--app', 'Claude Code'], capture_output=True, text=True, env=dict(os.environ, ANET_CONTEXT_HOME=work + '/pc')); check('the command', p.returncode == 0 and 'memories' in p.stdout and 'Not yet' in everything(), p.stdout + p.stderr)
        p = subprocess.run([sys.executable, HERE + '/../anet_context.py', 'sync', d, '--stop'], capture_output=True, text=True, env=dict(os.environ, ANET_CONTEXT_HOME=work + '/pc')); check('... and its end', c.folders(a) == [] and md('lamp'), p.stdout + p.stderr)
    finally: a.drop(); sim.end(); shutil.rmtree(work, ignore_errors=True)


def stdio(sim, work):
    print('As an AI program starts it')
    for old in (True, False):
        sim.do('later 90000000'); sim.do('remove 0'); sim.do('remove 1'); sim.do('remove 2'); p = subprocess.Popen([sys.executable, HERE + '/../anet_context.py', 'mcp', '--port', sim.tty], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=dict(os.environ, ANET_CONTEXT_HOME=work + '/fresh'))
        def ask(i, method, **q):
            if not old: q['_meta'] = c.meta('codex-mcp-client')
            p.stdin.write(json.dumps(dict(jsonrpc='2.0', id=i, method=method, params=q)) + '\n'); p.stdin.flush(); return json.loads(p.stdout.readline())
        r = ask(1, 'initialize', protocolVersion='2025-06-18', capabilities={}, clientInfo=dict(name='codex-mcp-client', version='1')) if old else ask(1, 'server/discover'); check(('older handshake' if old else 'present revision') + ': opens without the card being asked', 'instructions' in r['result'], r)
        if old: p.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n')
        check('lists the tools', len(ask(2, 'tools/list')['result']['tools']) == 6); sim.keys = ['yes always']; r = ask(3, 'tools/call', name='context_start', arguments=dict(project='demo')); check('the first question waits for the key and is answered', 'Records from' in text(r['result']) and ('resultType' in r['result']) != old and sim.asked[-1][2] == 'codex-mcp-client', r); check('nonsense gets an error', 'error' in ask(4, 'no/such')); p.stdin.close(); check('it ends with its input', p.wait(5) == 0)
    p = subprocess.run([sys.executable, HERE + '/../anet_context.py', 'mcp', '--port', '/nowhere', '--no-network'], input=json.dumps(dict(jsonrpc='2.0', id=1, method='tools/list')) + '\n' + json.dumps(dict(jsonrpc='2.0', id=2, method='tools/call', params=dict(name='card_status'))) + '\n', capture_output=True, text=True, env=dict(os.environ, ANET_CONTEXT_HOME=work + '/none')); check('without a card the tools are listed, and a call says where to look', 'context_start' in p.stdout, p.stdout + p.stderr)


if __name__ == '__main__':
    d = sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp(prefix='ctx-build-'); subprocess.run(['bash', HERE + '/build.sh', d], check=True); main(d); tf(d); copy(d); print(f'{len(bad)} wrong' if bad else 'all good'); sys.exit(bool(bad))
