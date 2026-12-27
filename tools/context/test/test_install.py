#!/usr/bin/env python3
"""The installer in homes of its own: nothing of this computer is read or written. With a real `claude` in the PATH its own command is used, in such a home."""
import hashlib, json, os, shutil, stat, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); P = os.path.realpath(HERE + '/../anet_context.py'); bad = 0


def check(what, ok, more=''):
    global bad; bad += not ok; print(('  ok    ' if ok else '  WRONG ') + what + ('' if ok else f'   {more}'))


def run(home, *a, path='/usr/bin:/bin', stdin=''): r = subprocess.run([sys.executable, P, *a], env=dict(HOME=home, PATH=path), capture_output=True, text=True, input=stdin); return r.returncode, r.stdout + r.stderr
def tree(home): return {os.path.relpath(os.path.join(d, f), home): (open(os.path.join(d, f), 'rb').read(), stat.S_IMODE(os.stat(os.path.join(d, f)).st_mode)) for d, _, fs in os.walk(home) for f in fs}
def home(**files):
    h = tempfile.mkdtemp(prefix='ctx-inst-')
    for n, t in files.items():
        f = os.path.join(h, NAMES[n]); os.makedirs(os.path.dirname(f), exist_ok=True)
        if t is not None: open(f, 'w', newline='').write(t); os.chmod(f, 0o640)
    return h
DESK = 'Library/Application Support/Claude' if sys.platform == 'darwin' else '.config/Claude'
NAMES = dict(cursor='.cursor/mcp.json', codex='.codex/config.toml', gemini='.gemini/settings.json', desktop=DESK + '/claude_desktop_config.json')

J = ['{}', '{\n}\n', '{"mcpServers": {}}', '{ "mcpServers" : { } , "x": 1 }', '{\r\n\t"a": {"mcpServers": {"no": 1}},\r\n\t"mcpServers": {\r\n\t\t"other": {"command": "x", "env": {"KEY": "s\\"}{[ecret"}}\r\n\t}\r\n}', '{"a": [{"mcpServers": {}}, "}"], "z": "mcpServers"}', '{"theme": "dunkel ü 中", "mcpServers": {"b": {"args": ["{"]}}}', '', '\n']
T = ['', 'model = "x"', 'model = "x"\n\n[mcp_servers.other]\ncommand = "y"\n[mcp_servers.other.env]\nKEY = "s"\n', '# only words\r\n']
for t in J:
    for n in ('cursor', 'gemini', 'desktop'):
        h = home(**{n: t}); was = tree(h); c, o = run(h, 'install', '--yes'); d = json.load(open(os.path.join(h, NAMES[n]))); old = json.loads(t) if t.strip() else {}; e = d['mcpServers'].pop('anet-card'); old.setdefault('mcpServers', {})
        fine = c == 0 and d == old and e['args'] == [h + '/.anet-context/anet_context.py', 'mcp'] and 'secret' not in o; c2, o2 = run(h, 'install', '--yes'); c3, o3 = run(h, 'uninstall')
        check(f'{n} {t[:36]!r}: in, again nothing to do, out byte for byte', fine and 'Nothing to do' in o2 and c3 == 0 and tree(h) == was, (o, o2, o3)); shutil.rmtree(h)
for t in T:
    h = home(codex=t); was = tree(h); c, o = run(h, 'install', '--yes'); s = open(h + '/.codex/config.toml', newline='').read(); c2, o2 = run(h, 'install', '--yes'); c3, o3 = run(h, 'uninstall')
    check(f'codex {t[:30]!r}: in, again nothing to do, out byte for byte', c == 0 and s.startswith(t) and '[mcp_servers.anet-card]' in s and 'Nothing to do' in o2 and tree(h) == was, (o, o2, o3)); shutil.rmtree(h)
h = home(cursor=None, codex=None); c, o = run(h, 'install', '--yes'); made = os.path.exists(h + '/.cursor/mcp.json'); run(h, 'uninstall'); check('no file yet: made, and gone afterwards', made and not tree(h), tree(h)); shutil.rmtree(h)
h = home(cursor='{"a": 1}', codex='x = 1\n'); was = tree(h); c, o = run(h, 'install'); check('without a yes only the preview', c == 2 and 'Nothing was written' in o and '+ ' in o and tree(h) == was, o)
c, o = run(h, 'install', '--yes', '--only', 'codex'); check('--only: the others stay', c == 0 and tree(h)['.cursor/mcp.json'] == was['.cursor/mcp.json'] and 'anet-card' in open(h + '/.codex/config.toml').read(), o)
open(h + '/.codex/config.toml', 'a').write('later = 2\n'); c, o = run(h, 'uninstall'); check('what was added later stays', open(h + '/.codex/config.toml').read() == 'x = 1\nlater = 2\n', open(h + '/.codex/config.toml').read())
run(h, 'install', '--yes'); f = h + '/.cursor/mcp.json'; s = open(f).read().replace('"mcp"]', '"mcp", "--log"]'); open(f, 'w').write(s); c, o = run(h, 'uninstall'); check('an entry changed by hand is left and named', c == 1 and 'NOT taken out' in o and open(f).read() == s and 'anet-card' not in open(h + '/.codex/config.toml').read(), o); shutil.rmtree(h)
for n, t in (('cursor', '{"a": 1, // a word\n}'), ('cursor', '[1]'), ('cursor', '{"mcpServers": {"anet-card": 3}}'), ('cursor', '{"mcpServers": null}'), ('cursor', '{"mcpServers": []}'), ('cursor', '{"mcpServers": {"anet-card": {"command": "mine"}}}'), ('codex', '[mcp_servers.anet-card]\ncommand = "mine"\n'), ('codex', 'x = = 1\n')):
    h = home(**{n: t}); was = tree(h); c, o = run(h, 'install', '--yes'); check(f'{n} {t[:40]!r}: left alone, with a word', tree(h)[NAMES[n]] == was[NAMES[n]] and 'left alone' in o, o); shutil.rmtree(h)
h = home(cursor='{}'); os.rename(h + '/.cursor/mcp.json', h + '/real.json'); os.symlink('../real.json', h + '/.cursor/mcp.json'); run(h, 'install', '--yes'); check('a link stays a link', os.path.islink(h + '/.cursor/mcp.json') and 'anet-card' in open(h + '/real.json').read()); run(h, 'uninstall'); check('... and back', open(h + '/real.json').read() == '{}'); shutil.rmtree(h)
h = home(); c, o = run(h, 'install', '--yes'); check('no AI program here: said, nothing written', c == 1 and 'No AI program' in o and not tree(h), o); shutil.rmtree(h)
if real := shutil.which('claude'):
    h = home(); b = h + '/bin'; os.mkdir(b); os.symlink(real, b + '/claude'); path = b + ':' + os.path.dirname(shutil.which('node') or '/usr/bin/x') + ':/usr/bin:/bin'
    c, o = run(h, 'install', '--yes', path=path); e = json.load(open(h + '/.claude.json'))['mcpServers'].get('anet-card', {}) if os.path.exists(h + '/.claude.json') else {}; check('Claude Code itself, by its own command', c == 0 and e.get('args') == [h + '/.anet-context/anet_context.py', 'mcp'], o)
    r = subprocess.run([b + '/claude', 'mcp', 'list'], env=dict(HOME=h, PATH=path), capture_output=True, text=True, cwd=h, timeout=60); check('... which starts it and reports it as connected', 'anet-card' in r.stdout and 'onnected' in r.stdout and 'ailed' not in r.stdout, r.stdout + r.stderr)
    c, o = run(h, 'uninstall', path=path); check('... and out again', c == 0 and 'anet-card' not in json.load(open(h + '/.claude.json')).get('mcpServers', {}), o); shutil.rmtree(h)
print(f'{bad} wrong' if bad else 'all good'); sys.exit(bad != 0)
