#!/usr/bin/env python3
"""Re-beat staged WordPress manifest rows by what each PUBLISHER says it is.

Batch 57 held 2,094 measured rows back because they were grouped by host
suffix (CLAUDE.md, "A beat named after the tool that found it is not a
classification"). This reads a TSV of homepage readings
(portal, http_code, effective_host, title, og:site_name, description) and the
staged manifests, and writes one candidate manifest per publisher class.

Evidence, in order: the site's own <title>/site name; then the JPRS-attested
domain type (only a company can hold .co.jp, only a school .ed.jp, only a
local government .lg.jp); then the meta description. A host none of them
classifies stays staged -- never a guessed beat.

  classify_staged_hosts.py HOME.tsv OUTDIR BATCH staged1.txt [staged2.txt ...]
"""
import sys, re, collections, urllib.parse

T = [  # (beat, category, regex) -- first match wins
 ('jplib', 'library', r'図書館|library'),
 ('jpculture', 'culture', r'美術館|博物館|資料館|記念館|科学館|文学館|水族館|動物園|植物園|ミュージアム|museum|aquarium|\bzoo\b|ギャラリー|gallery|プラネタリウム|天文台|美術舘|絵本の館|文化館'),
 ('jpheal', 'health', r'病院|クリニック|医院|診療所|医療法人|医療センター|歯科|薬局|看護|介護|福祉|老人|ホスピタル|hospital|clinic|medical'),
 ('jpacad', 'research', r'大学|短期大学|高等専門学校|university|college|研究所|研究センター|研究機構|学会|institute|RIKEN'),
 ('jpschool', 'education', r'高等学校|高校|中学校|小学校|学園|幼稚園|保育園|こども園|専門学校|教育委員会|school|academy'),
 ('jpculture', 'culture', r'文化会館|市民会館|ホール|劇場|文化センター|公民館|theater|theatre|交響楽団|オーケストラ'),
 ('jpgov', 'government', r'市役所|町役場|村役場|県庁|区役所|(都|道|府|県|市|区|町|村)(公式)?(ホームページ|ウェブサイト|Webサイト)'),
 ('jptourism', 'tourism', r'観光|道の駅|温泉|tourism|tourist|おでかけ'),
 ('', '', r'協会|組合|連合会|協議会|機構|公社|法人会|商工会|財団|社団'),   # too mixed to be one beat: stays staged
 ('jpcorp', 'corporate', r'株式会社|有限会社|合同会社|ホールディングス|Inc\.|Co\.,|Corp\b'),
 ('jpmedia', 'media', r'新聞|マガジン|magazine|放送|ラジオ|テレビ|FM\b|ジャーナル'),
]
H = [
 ('jpgov', 'government', r'(\.lg\.jp|\.go\.jp)$|^(city|town|vill|pref)\.'),
 ('jpacad', 'research', r'\.ac\.jp$'), ('jpschool', 'education', r'\.ed\.jp$'),
 ('jpcorp', 'corporate', r'\.co\.jp$'),
]
# Read by hand 2026-11-25/29: a beauty clinic and a cosmetics lab matching
# 研究所, and a supplement shop, are not what their match says.
HAND = {'kyumed.jp': '', 'tsrh.jp': '', 'f85.jp': ''}
LABEL = {
 'jpculture': 'Japanese museums, galleries, aquariums, halls and cultural centres',
 'jplib': 'Japanese public libraries',
 'jpheal': 'Japanese hospitals, clinics and care providers',
 'jpgov': 'Japanese towns and villages (official sites)',
 'jpacad': 'Japanese universities and research institutes',
 'jpschool': 'Japanese schools and boards of education',
 'jptourism': 'Japanese tourism associations and visitor sites',
 'jpcorp': 'Japanese companies (airport operators, makers, regional firms)',
 'jpmedia': 'Japanese community radio and local media',
}

def host_of(u):
    return re.sub(r'^www\.', '', urllib.parse.urlsplit(u).netloc.lower()).split(':')[0]

def classify(host, code, title, site, desc):
    if host in HAND or code != '200':
        return '', '', ''
    for b, c, rx in T:
        if re.search(rx, title + ' ' + site, re.I):
            return b, c, 'title'
    for b, c, rx in H:
        if re.search(rx, host):
            return b, c, 'jprs-suffix'
    for b, c, rx in T:
        if re.search(rx, desc, re.I):
            return b, c, 'description'
    return '', '', ''

def main():
    home, outdir, batch = sys.argv[1], sys.argv[2], sys.argv[3]
    cls = {}
    for l in open(home, encoding='utf-8'):
        r = l.rstrip('\n').split('\t'); r += [''] * (6 - len(r))
        cls[host_of(r[0])] = classify(host_of(r[0]), r[1], r[3], r[4], r[5]) + (r[3][:100],)
    out = collections.defaultdict(list); staged = []; n = 0
    for f in sys.argv[4:]:
        for l in open(f, encoding='utf-8'):
            if l.startswith('#') or not l.strip():
                continue
            p = l.rstrip('\n').split('|'); n += 1
            b, c, basis, _ = cls.get(host_of(p[6]), ('', '', '', ''))
            if not b:
                staged.append(l); continue
            p[0] = re.sub(r'^JO\d+_', 'JO%s_' % batch, p[0]); p[3] = c
            out[b].append('|'.join(p) + '\n')
    hdr = '# id|mode|want|category|record_type|tags|portal|name|name_ja|url|probe|description|opts\n'
    for b, rows in sorted(out.items()):
        with open('%s/candidate-sources-batch%s.%s.txt' % (outdir, batch, b), 'w', encoding='utf-8') as o:
            o.write('# Batch %s — beat %s: %s — every WordPress collection their REST root advertises\n'
                    '# Publisher class read from each site\'s own homepage title, else its JPRS-attested domain type.\n'
                    % (batch, b, LABEL[b]) + hdr + ''.join(rows))
        print('%-10s %5d rows' % (b, len(rows)))
    with open('%s/staged-unclassified.txt' % outdir, 'w', encoding='utf-8') as o:
        o.writelines(staged)
    with open('%s/host-classes.tsv' % outdir, 'w', encoding='utf-8') as o:
        o.write('host\tbeat\tcategory\tbasis\ttitle\n')
        for h, v in sorted(cls.items()):
            o.write('\t'.join((h,) + v) + '\n')
    print('staged (unclassified) %d of %d' % (len(staged), n))

if __name__ == '__main__':
    main()
