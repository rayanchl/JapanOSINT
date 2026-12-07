#!/usr/bin/env python3
"""Read the newest post titles of every WordPress REST root a manifest names.

A record count cannot see a lapsed or injected domain (CLAUDE.md: "An official
domain is not forever"). This asks each REST root for 30 post titles and
flags: SPAM? (gambling/pharma vocabulary -- a question for a human, the list
has false positives such as a band called SEX MACHINEGUNS), ODDSCRIPT
(Cyrillic/Thai/Arabic), PLACEHOLDER (only WordPress's "Hello world!"), NONJP.

  wp_title_scan.py OUT.tsv manifest1.txt [manifest2.txt ...]
"""
import sys, re, json, subprocess, concurrent.futures as cf

# THE request conditions and TLS context (rule 4c): jo_http / jo_tls.
import jo_http as _jo_http
import jo_tls as _jo_tls
JO_CURL_TLS = _jo_tls.curl_args()
SPAM = re.compile(r'casino|カジノ|slot|スロット|togel|judi|\bbet\b|betting|poker|viagra|cialis|'
                  r'pharmacy|アダルト|\bloan|crypto|bitcoin|\bsex|porn|escort|バカラ|オンカジ|'
                  r'bonus|gacor|khuyến|cá cược|nhà cái', re.I)

def roots_of(files):
    roots = {}
    for f in files:
        for l in open(f, encoding='utf-8'):
            if l.startswith('#'):
                continue
            p = l.split('|')
            if len(p) < 10:
                continue
            u = p[9]; i = u.find('/wp/v2/')
            if i > 0:
                roots.setdefault(u[:i], p[6])
    return roots

def one(root):
    sep = '&' if 'rest_route=' in root else '?'
    u = root + '/wp/v2/posts' + sep + 'per_page=30&_fields=title,link'
    try:
        r = subprocess.run(['curl', *JO_CURL_TLS, '-sS', '-L', '--compressed', '--max-time', '30',
                            *_jo_http.curl_header_args(u), u],
                           capture_output=True, timeout=45)
        d = json.loads(r.stdout.decode('utf-8', 'replace'))
        ts = [(x.get('title') or {}).get('rendered', '') for x in d
              if isinstance(x, dict)] if isinstance(d, list) else []
    except Exception:
        return root, 'ERR', 0, ''
    hits = [t for t in ts if SPAM.search(t)]
    odd = [t for t in ts if re.search(r'[Ѐ-ӿ฀-๿؀-ۿ]', t)]
    jp = sum(bool(re.search(r'[぀-ヿ一-鿿]', t)) for t in ts)
    real = [t for t in ts if t.strip() and not re.match(r'^\s*Hello world!?\s*$', t)]
    v = ('SPAM?' if hits else 'ODDSCRIPT' if odd else
         'PLACEHOLDER' if ts and not real else 'NONJP' if ts and jp == 0 else 'ok')
    return root, v, len(ts), ' || '.join(hits or odd or ts[:2]).replace('\t', ' ')[:200]

def main():
    out, files = sys.argv[1], sys.argv[2:]
    with cf.ThreadPoolExecutor(12) as ex, open(out, 'w', encoding='utf-8') as o:
        o.write('rest_root\tverdict\ttitles\tsample\n')
        for r in ex.map(one, sorted(roots_of(files))):
            o.write('\t'.join(map(str, r)) + '\n')

if __name__ == '__main__':
    main()
