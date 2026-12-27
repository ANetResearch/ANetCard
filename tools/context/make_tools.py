#!/usr/bin/env python3
"""Writes firmware/main/ctx_tools.h, what the card tells an agent, from anet_context.py, so both say the same. --check: only compares."""
import json, os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import anet_context as c

j = lambda v: json.dumps(v, ensure_ascii=False, separators=(',', ':'))
inside = lambda v: j(v)[1:-1]                    # members without the braces
raw = lambda name, s: f'inline constexpr char {name}[] = R"~({s})~";\n'
text = ('// Made by tools/context/make_tools.py from tools/context/anet_context.py. Do not change it here.\n#pragma once\n\nnamespace ctx {\n\n'
        + raw('kServer', j(c.SERVER)) + raw('kCapabilities', j(c.CAPABILITIES)) + raw('kInstructions', c.INSTRUCTIONS) + raw('kDataNote', c.DATA_NOTE) + raw('kTools', inside(dict(tools=c.TOOLS)))
        + raw('kResources', inside(dict(resources=c.RESOURCES))) + raw('kPrompts', inside(dict(prompts=c.PROMPTS))) + raw('kWrapUp', inside(c.WRAP_UP)) + '\n}  // namespace ctx\n')
path = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../firmware/main/ctx_tools.h')
if '--check' in sys.argv: sys.exit(0 if open(path, encoding='utf-8').read() == text else 'firmware/main/ctx_tools.h is old: run make_tools.py')
open(path, 'w', encoding='utf-8').write(text)
