#!/usr/bin/env python3
"""Asks the model service of the card (firmware/main/mm.cc: same address, model and settings). One request a line on standard input,
{"id", "system", "user", "max"}; one answer a line on standard output, {"id", "text" or "error", "ms", "in", "out"}.
Runs on the computer that holds the key, ~/.config/anetcard/minimax.key (or MINIMAX_KEY_FILE); the key is neither printed nor passed on."""
import concurrent.futures as cf, json, os, sys, time, urllib.error, urllib.request

key = open(os.path.expanduser(os.environ.get('MINIMAX_KEY_FILE', '~/.config/anetcard/minimax.key'))).read().strip()


def ask(q):
    body = json.dumps(dict(model=q.get('model', 'MiniMax-M3.1-Flash'), max_tokens=q['max'], output_config=dict(effort='low'), system=q['system'], messages=[dict(role='user', content=q['user'])]), ensure_ascii=False).encode()
    for n in range(4):
        t = time.time()
        try:
            r = urllib.request.Request('https://api.minimax.cn/anthropic/v1/messages', body, {'Content-Type': 'application/json', 'Authorization': 'Bearer ' + key, 'x-api-key': key, 'anthropic-version': '2023-06-01'})
            a = json.load(urllib.request.urlopen(r, timeout=90))
            return dict(id=q['id'], text=''.join(p.get('text', '') for p in a.get('content', []) if p.get('type') == 'text'), stop=a.get('stop_reason'), ms=round(1000 * (time.time() - t)), **{'in': a['usage']['input_tokens'], 'out': a['usage']['output_tokens']})
        except urllib.error.HTTPError as e:
            why = f'HTTP {e.code}'
            if e.code == 429: break        # the limit is shared with cards in use: stop at once
        except Exception as e: why = type(e).__name__
        time.sleep(2 ** n)
    return dict(id=q['id'], error=why)


with cf.ThreadPoolExecutor(6) as pool:
    for a in pool.map(ask, [json.loads(s) for s in sys.stdin if s.strip()]): print(json.dumps(a, ensure_ascii=False), flush=True)
