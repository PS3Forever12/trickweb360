import re, sys, pathlib

SCRIPT = re.compile(rb'<script\b[^>]*>.*?(?=</script\s*>)</script\s*>', re.I | re.S)
SCRIPT_EMPTY = re.compile(rb'<script\b[^>]*/>', re.I)
COMMENT = re.compile(rb'<!--.*?-->', re.S)
NOSCRIPT = re.compile(rb'<noscript\b[^>]*>.*?(?=</noscript\s*>)</noscript\s*>', re.I | re.S)
ATTR = re.compile(rb'''[ ](?:on[a-z-]+|aria-[a-z0-9-]+|data-(?!xbw-node|src\b|srcset|original|lazy-src|lazy\b)[a-z0-9_-]+)\s*=\s*(?:"[^"]*"|'[^']*'|[^\s>]+)''', re.I)
SRCSET = re.compile(rb'[ ]srcset\s*=\s*(?:"[^"]*"|\'[^\']*\'|[^\s>]+)', re.I)
PI = re.compile(rb'<\?[^\n]*?\?>')

KEEP = {
    'mdn': '/root/mdn.html',
    'habr': '/root/habr.html',
    'wiki': '/root/wiki.html',
    'amd': '/root/amd.html',
    'pspx': '/root/pspx-prepass.html',
}

def strip(name, path):
    raw = pathlib.Path(path).read_bytes()
    n_scripts = len(SCRIPT.findall(raw)) + len(SCRIPT_EMPTY.findall(raw))
    n_comments = len(COMMENT.findall(raw))
    out = SCRIPT.sub(b'', raw)
    out = SCRIPT_EMPTY.sub(b'', out)
    out = NOSCRIPT.sub(b'', out)
    out = COMMENT.sub(b'', out)
    out = PI.sub(b'', out)
    n_attr = len(ATTR.findall(out)) + len(SRCSET.findall(out))
    out = ATTR.sub(b'', out)
    out = SRCSET.sub(b'', out)
    before, after = len(raw), len(out)
    pct = 100.0 * (before - after) / before
    print(f'{name:6} {before:9} -> {after:9} bytes  (-{pct:4.1f}%)  scripts={n_scripts:4} comments={n_comments:4} attrs={n_attr:5}')
    pathlib.Path(f'/root/pruned-{name}.html').write_bytes(out)

for name, path in KEEP.items():
    if pathlib.Path(path).exists():
        strip(name, path)
    else:
        print(name, 'missing', path)
