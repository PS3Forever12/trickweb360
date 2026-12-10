import re, os

FILES = ['amd-prepass.html', 'wiki-prepass.html', 'habr-prepass.html', 'mdn2-prepass.html']

def measure(path):
    s = open(path, encoding='utf-8', errors='replace').read()
    n = len(s)
    out = {'total': n}
    def block(tag):
        return sum(len(m.group(0)) for m in re.finditer(r'<%s\b[^>]*>.*?</%s\s*>' % (tag, tag), s, re.S | re.I))
    out['script'] = block('script')
    out['style'] = block('style')
    out['svg'] = block('svg')
    out['iframe'] = block('iframe')
    out['noscript'] = block('noscript')
    out['template'] = block('template')
    out['comment'] = sum(len(m.group(0)) for m in re.finditer(r'<!--.*?-->', s, re.S))
    out['data_uri'] = sum(len(m.group(0)) for m in re.finditer(r'data:[^"\'\s)]{200,}', s))
    out['hidden_input'] = sum(len(m.group(0)) for m in re.finditer(r'<input[^>]*type=["\']?hidden[^>]*>', s, re.I))
    out['inline_style_attr'] = sum(len(m.group(0)) for m in re.finditer(r'\sstyle="[^"]*"', s, re.I))
    return out

for f in FILES:
    if not os.path.exists(f):
        continue
    m = measure(f)
    t = m['total']
    print(f"{f:22s} total={t/1024:8.1f} KB")
    parts = {k: v for k, v in m.items() if k != 'total' and v}
    for k, v in sorted(parts.items(), key=lambda x: -x[1]):
        print(f"    {k:18s} {v/1024:8.1f} KB  {v*100.0/t:5.1f}%")
    removable = m['script'] + m['style'] + m['svg'] + m['iframe'] + m['noscript'] + m['template'] + m['comment'] + m['hidden_input']
    print(f"    {'ИТОГО вырезаемо':18s} {removable/1024:8.1f} KB  {removable*100.0/t:5.1f}%")
