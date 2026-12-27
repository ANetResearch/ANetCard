#!/usr/bin/env python3
"""The showing of the second brain: the card is plugged in, its owner presses A once, then three separate sessions of Claude Code
ask it three different questions, and none of them asks the owner again.

    show.py --port PORT                       the card is at this computer
    show.py --ssh HOST --port PORT --program PATH/anet_context.py     the card is at another one, reached over ssh

The card runs an image built with ANETCARD_TEST_BUILD=show: invented memories in a store of its own ("mind lamp" on the console puts
them there and forgets every computer), and only a hand on its keys can consent. --record FILE keeps what was said, for pictures."""
import argparse, json, os, shutil, subprocess, sys, tempfile, time

QUESTIONS = ['我在准备台灯的下一版。有供应商报价注塑 ABS 外壳，价格是现在的三分之一，还附送配套手机应用。要接受吗？最多六句话。',
             '这个项目还有什么没有定下来？用一两句话回答。',
             '按我平时的时间，这一周先做什么？最多四句话。']


def session(question, config, folder, model):
    """One session of its own. Returns what it called and what it said."""
    r = subprocess.run(['claude', '-p', question, '--strict-mcp-config', '--mcp-config', config, '--allowedTools', 'mcp__anet-card', '--model', model, '--max-turns', '14', '--output-format', 'stream-json', '--verbose'],
                       cwd=folder, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=300)
    calls, said = [], ''
    for line in r.stdout.splitlines():
        try: m = json.loads(line)
        except ValueError: continue
        if m.get('type') == 'result': said = m.get('result') or said
        if m.get('type') not in ('assistant', 'user'): continue
        for b in m['message']['content']:
            if not isinstance(b, dict): continue
            if b.get('type') == 'tool_use' and b['name'].startswith('mcp__'): calls.append([b['name'].split('__')[-1], b['input']])
            if b.get('type') == 'tool_result' and b.get('is_error'): calls.append(['refused', str(b['content'])[:200]])
    return calls, said.strip() or 'no answer: ' + r.stderr[-300:]


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('--port', required=True); a.add_argument('--ssh'); a.add_argument('--program', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'anet_context.py'))
    a.add_argument('--home', help='folder for the keys of this showing; it is new each time when left out'); a.add_argument('--model', default='sonnet'); a.add_argument('--record'); o = a.parse_args()
    work = tempfile.mkdtemp(prefix='lamp-'); folder = os.path.join(work, '台灯'); os.mkdir(folder)
    if o.ssh: server = dict(command='ssh', args=['-o', 'BatchMode=yes', o.ssh, f'ANET_CONTEXT_HOME={o.home or "$HOME/.anet-context-show"} python3 {o.program} mcp --port {o.port}'])
    else: server = dict(command=sys.executable, args=[os.path.abspath(o.program), 'mcp', '--port', o.port], env=dict(ANET_CONTEXT_HOME=o.home or os.path.join(work, 'home')))
    config = os.path.join(work, 'mcp.json'); json.dump(dict(mcpServers={'anet-card': server}), open(config, 'w')); record = []
    try:
        for i, q in enumerate(QUESTIONS):
            print(f'\n会话 {i + 1}  {time.strftime("%H:%M:%S")}\n> {q}', flush=True)
            if i == 0: print('  卡片将询问一次。请在卡片上按 A 键（“始终允许”已选中）。', flush=True)
            t = time.time(); calls, said = session(q, config, folder, o.model); s = round(time.time() - t, 1)
            print(''.join(f'  · {n} {json.dumps(x, ensure_ascii=False) if n != "refused" else x}\n' for n, x in calls) + f'\n{said}\n({s} s)', flush=True); record.append(dict(question=q, calls=calls, said=said, seconds=s))
    finally: shutil.rmtree(work, ignore_errors=True)
    if o.record: json.dump(record, open(o.record, 'w'), ensure_ascii=False, indent=1)


main()
