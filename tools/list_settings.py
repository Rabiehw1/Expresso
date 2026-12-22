#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Espresso contributors
# SPDX-License-Identifier: MPL-2.0
"""Builds bin/resources/settings-catalogue.json from the game menu's settings registry.

Each S_* line in src/gui/wxgui/GameMenu/GameMenuSettings.cpp is one setting. Arcadia copies the
catalogue (as assets/wiiu-settings.json) and `espresso --list-settings` prints it.

    python3 tools/list_settings.py          write the catalogue
    python3 tools/list_settings.py --check  fail if the catalogue is out of date
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE = os.path.join(ROOT, 'src', 'gui', 'wxgui', 'GameMenu', 'GameMenuSettings.cpp')
OUTPUT = os.path.join(ROOT, 'bin', 'resources', 'settings-catalogue.json')

KINDS = {'S_BOOL': 'bool', 'S_ENUM': 'enum', 'S_INT': 'integer', 'S_FLOAT': 'float', 'S_TEXT': 'string'}
APPLY = {
    'Live': '',
    'NextGame': 'Changes apply from the next game.',
    'Restart': 'Changes apply when Espresso starts again.',
}


def split_args(text):
    """Splits a macro's arguments at top-level commas, keeping strings and nested calls whole."""
    args, depth, cur, i, in_str = [], 0, '', 0, False
    while i < len(text):
        c = text[i]
        if in_str:
            cur += c
            if c == '\\':
                cur += text[i + 1]
                i += 1
            elif c == '"':
                in_str = False
        elif c == '"':
            in_str = True
            cur += c
        elif c in '({':
            depth += 1
            cur += c
        elif c in ')}':
            depth -= 1
            cur += c
        elif c == ',' and depth == 0:
            args.append(cur.strip())
            cur = ''
        else:
            cur += c
        i += 1
    if cur.strip():
        args.append(cur.strip())
    return args


def string_value(arg):
    arg = arg.strip()
    if not (arg.startswith('"') and arg.endswith('"')):
        raise ValueError(f'expected a string, got {arg}')
    return json.loads(arg)


def number_value(arg):
    arg = arg.strip()
    if arg in ('true', 'false'):
        return arg == 'true'
    value = float(arg)
    return int(value) if value.is_integer() and 'e' not in arg.lower() and '.' not in arg else value


def parse():
    rows = []
    pattern = re.compile(r'^\s*(S_[A-Z]+)\((.*)\);\s*$')
    with open(SOURCE, encoding='utf-8') as f:
        for number, line in enumerate(f, 1):
            m = pattern.match(line)
            if not m or m.group(1) not in KINDS:
                continue
            macro, args = m.group(1), split_args(m.group(2))
            kind = KINDS[macro]
            tab, group, section, key = (string_value(a) for a in args[:4])
            default = args[4]
            rest = args[5:]
            row = {'section': section, 'key': key, 'kind': kind}
            choices, labels, bounds = [], [], None
            if kind == 'enum':
                for value, label in re.findall(r'CH\(\s*([-0-9.]+)\s*,\s*("(?:[^"\\]|\\.)*")\s*\)', rest[0]):
                    choices.append(str(number_value(value)))
                    labels.append(json.loads(label))
                rest = rest[1:]
            elif kind in ('integer', 'float'):
                bounds = (number_value(rest[0]), number_value(rest[1]))
                rest = rest[3:]
            title, hint, apply = string_value(rest[0]), string_value(rest[1]), rest[2].strip()
            if apply not in APPLY:
                raise ValueError(f'line {number}: unknown apply {apply}')
            if kind == 'bool':
                row['default'] = number_value(default)
            elif kind == 'enum':
                row['default'] = str(number_value(default))
            elif kind in ('integer', 'float'):
                row['default'] = number_value(default)
            else:
                row['default'] = string_value(default)
            row['choices'] = choices
            if labels:
                row['labels'] = labels
            if bounds:
                row['min'], row['max'] = bounds
            row['title'] = title
            row['page'] = tab
            row['group'] = group
            note = APPLY[apply]
            row['hint'] = (hint + (' ' + note if note else '')).strip()
            rows.append(row)
    ids = [r['section'] + '.' + r['key'] for r in rows]
    duplicates = sorted({i for i in ids if ids.count(i) > 1})
    if duplicates:
        raise ValueError(f'settings listed twice: {duplicates}')
    return rows


def render(rows):
    return '[\n' + ',\n'.join(json.dumps(r, ensure_ascii=False) for r in rows) + '\n]\n'


def main():
    rows = parse()
    text = render(rows)
    if '--check' in sys.argv:
        try:
            current = open(OUTPUT, encoding='utf-8').read()
        except FileNotFoundError:
            current = ''
        if current != text:
            print('bin/resources/settings-catalogue.json is out of date: run python3 tools/list_settings.py')
            return 1
        print(f'{len(rows)} settings, catalogue up to date')
        return 0
    os.makedirs(os.path.dirname(OUTPUT), exist_ok=True)
    with open(OUTPUT, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    print(f'wrote {OUTPUT}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
