#!/usr/bin/env python3
"""Compare every __sig in library_em-x11.custom.js with the EM_JS prototype
of the same name in bridges.c.

A __sig string holds one character per wasm value, the first one for the
return value and one for each parameter, so its length must be one more than
the parameter count of the C prototype. A signature that carries an extra
character still links and runs, which is why such a mismatch can sit in the
tree unnoticed until an unrelated change exposes it.

Usage: python3 native/tools/check-bridge-signatures.py [--strict]

The checker tolerates the entries listed in bridge-signature-baseline.txt,
which are the mismatches that predate this check. Every other mismatch fails
the run. An entry whose file text no longer matches its baseline line either
changed or was fixed, and both cases are reported. --strict ignores the
baseline and fails on any mismatch, which is how the baseline gets retired
once those entries are corrected.

Exit status is 0 when the only mismatches are on the baseline, 1 otherwise.
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BRIDGES_C = ROOT / 'native' / 'em_x11' / 'bridges.c'
CUSTOM_JS = ROOT / 'native' / 'src' / 'lib' / 'library_em-x11.custom.js'
BASELINE = ROOT / 'native' / 'tools' / 'bridge-signature-baseline.txt'

EM_JS_PATTERN = re.compile(
    r'EM_(?:ASYNC_)?JS\s*\(\s*'
    r'([^,]+?)\s*,\s*'
    r'(em_x11_js_\w+)\s*,\s*'
    r'\(([^)]*)\)\s*,\s*\{',
    re.DOTALL)

SIG_PATTERN = re.compile(r'^\s*(\w+)__sig:\s*[\'"]([^\'"]+)[\'"]', re.MULTILINE)


def split_parameters(parameter_text):
    """Split a C parameter list on top level commas."""
    parameters = []
    depth = 0
    current = ''
    for character in parameter_text:
        if character == '(':
            depth += 1
        elif character == ')':
            depth -= 1
        if character == ',' and depth == 0:
            parameters.append(current)
            current = ''
            continue
        current += character
    parameters.append(current)
    return [item.strip() for item in parameters if item.strip()]


def read_em_js_parameters(bridges_text):
    """Return a dict of bridge name to (return type, parameter count)."""
    prototypes = {}
    for match in EM_JS_PATTERN.finditer(bridges_text):
        return_type = match.group(1).strip()
        name = match.group(2)
        parameter_text = match.group(3).strip()
        if parameter_text in ('', 'void'):
            parameter_count = 0
        else:
            parameter_count = len(split_parameters(parameter_text))
        prototypes[name] = (return_type, parameter_count)
    return prototypes


def read_baseline(path):
    """Return a dict of name to (sig, parameter count) from the baseline file."""
    entries = {}
    if not path.is_file():
        return entries
    for line in path.read_text(encoding='utf-8').splitlines():
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        fields = line.split()
        if len(fields) != 3:
            print(f'baseline: ignoring malformed line: {line}', file=sys.stderr)
            continue
        name, sig, parameter_count = fields
        entries[name] = (sig, int(parameter_count))
    return entries


def collect_entries(bridges_text, custom_text):
    """Pair every custom __sig with its EM_JS prototype."""
    prototypes = read_em_js_parameters(bridges_text)
    entries = []
    for name, sig in SIG_PATTERN.findall(custom_text):
        prototype = prototypes.get(name)
        entries.append({
            'name': name,
            'sig': sig,
            'parameters': None if prototype is None else prototype[1],
            'return_type': None if prototype is None else prototype[0],
        })
    return entries, prototypes


def classify(entries, baseline, strict):
    """Attach a status to every entry and count the outcomes."""
    counts = {'ok': 0, 'known': 0, 'mismatch': 0, 'skip': 0,
              'stale-baseline': 0}
    for entry in entries:
        expected = None if entry['parameters'] is None else entry['parameters'] + 1
        entry['expected'] = expected
        if expected is None:
            entry['status'] = 'skip'
        elif len(entry['sig']) == expected:
            entry['status'] = 'ok'
        else:
            recorded = baseline.get(entry['name'])
            unchanged = recorded == (entry['sig'], entry['parameters'])
            if unchanged and not strict:
                entry['status'] = 'known'
            else:
                entry['status'] = 'mismatch'
        counts[entry['status']] += 1

    for name, (sig, parameter_count) in baseline.items():
        current = next((entry for entry in entries if entry['name'] == name), None)
        if current is not None and current['status'] != 'ok':
            continue
        counts['stale-baseline'] += 1
        if current is not None:
            current['status'] = 'stale-baseline'
            counts['ok'] -= 1
            continue
        entries.append({
            'name': name, 'sig': sig, 'parameters': parameter_count,
            'return_type': None, 'expected': parameter_count + 1,
            'status': 'stale-baseline',
        })
    return counts


def describe(entry):
    if entry['status'] == 'skip':
        detail = 'no EM_JS prototype'
    elif entry['status'] == 'stale-baseline':
        detail = 'consistent now, drop the baseline line'
    else:
        detail = (f"c params {entry['parameters']}, "
                  f"expected {entry['expected']} characters")
    return (f"  {entry['status']:<14} {entry['name']:<40} "
            f"sig '{entry['sig']}' ({len(entry['sig'])}), {detail}")


def main():
    strict = '--strict' in sys.argv[1:]
    unknown = [item for item in sys.argv[1:] if item != '--strict']
    if unknown:
        print(f'check-bridge-signatures: unknown argument {unknown[0]}',
              file=sys.stderr)
        return 2

    for path in (BRIDGES_C, CUSTOM_JS):
        if not path.is_file():
            print(f'check-bridge-signatures: missing {path}', file=sys.stderr)
            return 1

    bridges_text = BRIDGES_C.read_text(encoding='utf-8')
    custom_text = CUSTOM_JS.read_text(encoding='utf-8')
    entries, prototypes = collect_entries(bridges_text, custom_text)
    baseline = read_baseline(BASELINE)
    counts = classify(entries, baseline, strict)

    print(f'bridges.c prototypes: {len(prototypes)}')
    print(f'custom __sig entries: {len(entries)}')
    print()
    for entry in entries:
        print(describe(entry))
    print()
    print(f"consistent {counts['ok']}, historical {counts['known']}, "
          f"mismatch {counts['mismatch']}, "
          f"no prototype {counts['skip']}, "
          f"stale baseline {counts['stale-baseline']}")

    if counts['stale-baseline']:
        print('stale baseline entries no longer mismatch, remove them from '
              f'{BASELINE.relative_to(ROOT)}')
    return 1 if counts['mismatch'] else 0


if __name__ == '__main__':
    sys.exit(main())
