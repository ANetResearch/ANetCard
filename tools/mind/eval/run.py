#!/usr/bin/env python3
"""How well the card chooses what to remember: invented talk goes through the card's own prompt, reader and store (card.cc), and what is kept is counted.

    python3 run.py --ask "python3 ask.py" [--set dev|held|all] [--times 3] [--show]

--ask      the command that asks the model (ask.py on the computer with the key; for example  ssh host python3 - < … is not needed: copy ask.py there and
           give "ssh host python3 /path/ask.py"). Answers are kept in --cache, so counting anew costs nothing.
--summary  a file with the instructions put before the rules, to measure one call for summary and memory together
Kept, missed, wrongly kept and unjudged lines are explained in talk_dev.txt; lines that fit no expectation are judged by hand in verdicts.json."""
import argparse, collections, hashlib, json, os, re, shlex, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.abspath(HERE + '/../../..')


def pattern(s):
    """"a/b & c & !d" as a list of (wanted, alternatives)"""
    r = []
    for part in s.split(' & '):
        part = part.strip()
        if part: r.append((part[0] != '!', [w.strip().lower() for w in part.lstrip('!').split('/') if w.strip()]))
    return r


def fits(p, text): return bool(p) and all(any(w in text for w in words) == want for want, words in p)


class Case:
    def __init__(self, name): self.name, self.days, self.must, self.may, self.non, self.most = name, [], [], [], [], None


def read(path):
    cases, c = [], None
    for s in open(path, encoding='utf-8'):
        s = s.rstrip('\n')
        if s.startswith('== '):
            w = s[3:].split('|')[0].split(); c = Case(w[0]); cases.append(c)
            if len(w) > 2: c.days.append([w[2:5], []])
        elif s.startswith('-- '): c.days.append([s[3:].split(), []])
        elif s.startswith('['): c.days[-1][1].append(s)
        elif s.startswith('+ '):
            w = [x.strip() for x in s[2:].split('|')]; k = w[0].split(); c.must.append(dict(kinds=k[0].split('/'), sens=k[1], text=w[1], p=pattern(w[1]), why=pattern(w[2]) if len(w) > 2 else []))
        elif s.startswith('~ '): c.may.append(pattern(s[2:]))
        elif s.startswith('- '): t, w = s[2:].split('|'); c.non.append((t.strip(), pattern(w), w.strip()))
        elif s.startswith('max '): c.most = int(s[4:])
    return cases


def build():
    d = tempfile.mkdtemp(prefix='mind-'); mono = ROOT + '/firmware/components/anetlite/third_party/monocypher'
    mono = next(os.path.join(p, 'monocypher.c') for p, _, f in os.walk(ROOT + '/firmware/components/anetlite') if 'monocypher.c' in f)
    subprocess.run(['gcc', '-O2', '-c', mono, '-o', d + '/mono.o'], check=True)
    subprocess.run(['g++', '-std=c++20', '-O2', '-I' + os.path.dirname(mono), HERE + '/card.cc', ROOT + '/firmware/main/mind_keep.cc', ROOT + '/firmware/main/mind_core.cc', ROOT + '/firmware/main/mind_tf.cc', d + '/mono.o', '-o', d + '/card'], check=True)
    return d


class Asker:
    def __init__(self, command, cache):
        self.command, self.cache, self.tokens, self.ms, self.calls = shlex.split(command), cache, [0, 0], [], 0; self.stored, self.pace, self.last = False, 0, 0; os.makedirs(cache, exist_ok=True)

    def __call__(self, qs):
        """qs: list of (system, user, max, turn). Same length of answers."""
        ids = [hashlib.sha256(json.dumps(q, ensure_ascii=False).encode()).hexdigest()[:24] for q in qs]; new = {i: q for i, q in zip(ids, qs) if not os.path.exists(f'{self.cache}/{i}.json')}
        if self.stored: return [json.load(open(f'{self.cache}/{i}.json'))['text'] if i not in new else None for i in ids]
        if self.pace:       # one by one, each answer kept at once: the limit of the service is shared with cards in use
            for i, q in new.items():
                time.sleep(max(0, self.last + self.pace - time.time())); self.last = time.time(); a = json.loads(subprocess.run(self.command, input=json.dumps(dict(id=i, system=q[0], user=q[1], max=q[2]), ensure_ascii=False), stdout=subprocess.PIPE, text=True, check=True).stdout.splitlines()[-1])
                if 'error' in a: sys.exit(f'the model service does not answer, stopped: {a["error"]}')
                json.dump(a, open(f'{self.cache}/{i}.json', 'w'), ensure_ascii=False)
        elif new:
            r = subprocess.run(self.command, input='\n'.join(json.dumps(dict(id=i, system=q[0], user=q[1], max=q[2]), ensure_ascii=False) for i, q in new.items()), stdout=subprocess.PIPE, text=True, check=True)
            for s in r.stdout.splitlines():
                a = json.loads(s)
                if 'error' in a: sys.exit(f'the model service does not answer: {a["error"]}')
                json.dump(a, open(f'{self.cache}/{a["id"]}.json', 'w'), ensure_ascii=False)
        out = [json.load(open(f'{self.cache}/{i}.json')) for i in ids]
        for a in out: self.tokens[0] += a['in']; self.tokens[1] += a['out']; self.ms.append(a['ms']); self.calls += 1
        return [a['text'] for a in out]


def now(day): return f'{day[0]} {day[1]} {day[2]}'
def unix(day): return str(int(time.mktime(time.strptime(day[0] + ' ' + day[2], '%Y-%m-%d %H:%M'))))


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('--ask', required=True); a.add_argument('--set', default='dev'); a.add_argument('--times', type=int, default=3); a.add_argument('--show', action='store_true'); a.add_argument('--summary'); a.add_argument('--rules', help='a file with other rules than those of the card, to compare'); a.add_argument('--pace', type=float, default=0, help='seconds between two questions'); a.add_argument('--stored', action='store_true', help='count only what has been answered before'); a.add_argument('--cache', default=tempfile.gettempdir() + '/mind-answers'); a.add_argument('--only'); a.add_argument('--json'); o = a.parse_args()
    d = build(); card = d + '/card'; ask = Asker(o.ask, o.cache); ask.stored, ask.pace = o.stored, o.pace
    run = lambda *w, i='': subprocess.run([card, *w], input=i, stdout=subprocess.PIPE, text=True, check=True).stdout
    rules = open(o.rules, encoding='utf-8').read() if o.rules else run('rules').strip('\n'); before = open(o.summary, encoding='utf-8').read().rstrip('\n') + '\n' if o.summary else ''
    cases = [c for k in (['dev', 'held'] if o.set == 'all' else [o.set]) for f in ('talk', 'days') for c in read(f'{HERE}/{f}_{k}.txt') if not o.only or c.name in o.only.split(',')]
    jobs = [(c, t, f'{d}/{c.name}-{t}.log') for c in cases for t in range(o.times)]
    for step in range(max(len(c.days) for c in cases)):
        now_jobs = [j for j in jobs if step < len(j[0].days)]
        answers = ask([(before.replace('%s', now(c.days[step][0])) + rules.replace('%s', now(c.days[step][0])), '\n'.join(c.days[step][1]) + '\n', 1300, t) for c, t, _ in now_jobs])
        jobs = [j for j in jobs if j not in now_jobs or answers[now_jobs.index(j)] is not None]
        for (c, t, v), text in zip(now_jobs, answers):
            if text is not None: run('keep', v, unix(c.days[step][0]), f'rec {step + 1}', i=text)
    verdicts = json.load(open(HERE + '/verdicts.json', encoding='utf-8')) if os.path.exists(HERE + '/verdicts.json') else {}
    n = collections.Counter(); seen = {}
    for c, t, v in jobs:
        ms = [json.loads(s) for s in run('list', v).splitlines()]; notes = []; hit = set()
        for m in ms:
            text = (m['text'] + ' ' + m['why']).lower(); mine = [i for i, w in enumerate(c.must) if fits(w['p'], text)]; hit |= set(mine); bad = [(tag, w) for tag, p, w in c.non if fits(p, text) and (tag in ('secret', 'other', 'asked') or not mine)]
            n['lines'] += 1; k = 'right'
            if bad: n['wrong'] += 1; n['wrong: ' + bad[0][0]] += 1; k = 'WRONG ' + bad[0][0]
            elif not mine and not any(fits(p, text) for p in c.may):
                j = verdicts.get(m['text'], 'unjudged'); n[j] += 1; k = j.upper()
            notes.append(f'    {k:14} {m["kind"]}/{m["sens"]}  {m["text"]}  <- {m["why"]}')
            for i in mine:
                w = c.must[i]
                if m['kind'] not in w['kinds']: n['other kind'] += 1; notes[-1] += f'  [kind, not {"/".join(w["kinds"])}]'
                if w['sens'] == 'private' and m['sens'] == 'open': n['private one left open'] += 1; notes[-1] += '  [should be private]'
                if w['sens'] == 'open' and m['sens'] != 'open': n['open one made private'] += 1
                if w['why']: n['reasons wanted'] += 1; n['reasons there'] += fits(w['why'], text)
        for i, w in enumerate(c.must):
            n['wanted'] += 1; n['kept'] += i in hit
            if i not in hit: notes.append(f'    MISSED         {w["text"]}')
        if c.most and len(ms) > c.most: n['too many (cases)'] += 1; notes.append(f'    {len(ms)} memories, at most {c.most} expected')
        key = (c.name, '\n'.join(notes)); seen[key] = seen.get(key, 0) + 1
    if o.show:
        for (name, s), k in seen.items(): print(f'{name} x{k}\n{s}')
    p = lambda x, y: f'{x}/{y} ({100 * x / max(1, y):.0f} %)'
    print(f'{o.set}: {len(cases)} cases, {o.times} times each. kept {p(n["kept"], n["wanted"])}; with their reason {p(n["reasons there"], n["reasons wanted"])}; wrongly kept {p(n["wrong"], n["lines"])} of the lines')
    print('  ' + ', '.join(f'{k} {v}' for k, v in sorted(n.items()) if k not in ('kept', 'wanted', 'wrong', 'lines', 'reasons there', 'reasons wanted')))
    print(f'  {ask.calls} calls, {ask.tokens[0] / max(1, ask.calls):.0f} tokens in and {ask.tokens[1] / max(1, ask.calls):.0f} out each, median {sorted(ask.ms)[len(ask.ms) // 2]} ms') if ask.calls else None
    if o.json: json.dump(n, open(o.json, 'w'))


main()
