import re, pathlib

TAG = re.compile(rb'<([a-zA-Z][a-zA-Z0-9-]*)\b')
SVG = re.compile(rb'<svg\b.*?</svg\s*>', re.I | re.S)
SCRIPT = re.compile(rb'<script\b[^>]*>.*?(?=</script\s*>)</script\s*>|<script\b[^>]*/>', re.I | re.S)
COMMENT = re.compile(rb'<!--.*?-->', re.S)
NOSCRIPT = re.compile(rb'<noscript\b[^>]*>.*?(?=</noscript\s*>)</noscript\s*>', re.I | re.S)
ATTR = re.compile(rb'''[ ](?:on[a-z-]+|aria-[a-z0-9-]+|svg:[a-z-]+)\s*=\s*(?:"[^"]*"|'[^']*'|[^\s>]+)''', re.I)

def tags(b):
    return len(TAG.findall(b))

for name in ('mdn', 'habr', 'wiki', 'amd', 'pspx'):
    path = pathlib.Path(f'/root/{name}.html')
    if not path.exists():
        path = pathlib.Path(f'/root/{name}-prepass.html')
    raw = path.read_bytes()
    a = tags(raw)
    b_raw = NOSCRIPT.sub(b'', COMMENT.sub(b'', SCRIPT.sub(b'', raw)))
    b = tags(b_raw)
    c_raw = SVG.sub(b'', b_raw)
    c = tags(c_raw)
    bytes_full = len(raw)
    bytes_bc = len(b_raw)
    bytes_c = len(c_raw)
    print(f'{name:6} tags {a:6} -> scripts/comments {b:6} (-{100*(a-b)/a:4.1f}%) -> +svg {c:6} (-{100*(a-c)/a:4.1f}%)   '
          f'bytes {bytes_full} -> {bytes_bc} -> {bytes_c}')
