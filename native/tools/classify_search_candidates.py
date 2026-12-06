#!/usr/bin/env python3
"""in: TSV id, template (with {q}), entity[, entity2].  out: TSV id, verdict, detail, href_must, n_result, bytes, final_url
Fetches the template with a real entity and an impossible one under the engine's own headers."""
import sys,os,re,html,time,json,threading,urllib.parse,urllib.request,urllib.error,concurrent.futures as cf,collections
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))  # this checkout's tools, not another's
import jo_tls,jo_http
CTX=jo_tls.context(); IMP='zzqx9nonexistent7q'
WALL=re.compile(r'just a moment|cf_chl_opt|attention required|pardon our interruption|captcha|are you a robot|access denied|unusual traffic|enable javascript|px-captcha|datadome|incapsula',re.I)
locks=collections.defaultdict(threading.Lock); last={}
def get(url):
    h=urllib.parse.urlsplit(url).netloc
    with locks[h]:
        w=1.5-(time.time()-last.get(h,0))
        if w>0: time.sleep(w)
        try:
            r=urllib.request.urlopen(urllib.request.Request(url,headers={k:v for k,v in jo_http.engine_headers(url).items() if k!='Accept-Encoding'}),timeout=30,context=CTX)
            out=(r.status,r.read(1500000),r.headers.get('Content-Type',''),r.geturl())
        except urllib.error.HTTPError as e:
            try: b=e.read(20000)
            except Exception: b=b''
            out=(e.code,b,e.headers.get('Content-Type','') if e.headers else '',url)
        except Exception as e:
            out=(-1,str(e)[:100].encode(),'',url)
        last[h]=time.time()
    return out
def anchors(body,base):
    s=set()
    for m in re.finditer(r'<a\b[^>]*href\s*=\s*["\']([^"\'#]+)["\']',body,re.I):
        u=urllib.parse.urljoin(base,html.unescape(m.group(1)))
        if u.startswith('http'): s.add(u)
    return s
def prefixes(urls):
    # "/first-segment/" among result links, most common first. ALL of them, not
    # the top one: on arXiv the navigation under /search/ outnumbers the /abs/
    # results, and judging only the most common prefix filed a real result
    # list as "no results" (2026-12-06).
    c=collections.Counter()
    for u in urls:
        p=urllib.parse.urlsplit(u); seg=p.path.split('/')
        if len(seg)>2 and seg[1]: c['/'+seg[1]+'/']+=1
    return c.most_common()
def prefix(urls):
    m=prefixes(urls)
    return m[0] if m else (None,0)
def one(row):
    id,tmpl=row[0],row[1]; ents=[e for e in row[2:] if e]
    best=None
    for ent in ents[:2]:
        q=urllib.parse.quote(ent)
        ua=tmpl.replace('{q}',q); st,b,ct,fin=get(ua)
        if st==-1: best=best or (id,'NET_ERR',b.decode('utf-8','replace'),'',0,0,ua); continue
        t=b.decode('utf-8','replace')
        if st in(401,403,429,503) or (WALL.search(t[:6000]) and len(t)<60000):
            w=WALL.search(t[:6000]); best=best or (id,'WALL' if (w or st in(403,429,503)) else 'HTTP_%d'%st,'HTTP %d %s'%(st,w.group(0) if w else ''),'',0,len(b),fin); continue
        if st>=400: best=best or (id,'HTTP_%d'%st,'','',0,len(b),fin); continue
        s=t.lstrip()[:1]
        if s in '{[' and 'html' not in ct:
            try: json.loads(t); return (id,'JSON','content-type %s'%ct,'',0,len(b),fin)
            except Exception: pass
        if t.lstrip().startswith('<?xml') or 'xml' in ct and 'html' not in ct: return (id,'XML','content-type %s'%ct,'',0,len(b),fin)
        uz=tmpl.replace('{q}',IMP); st2,b2,ct2,fin2=get(uz)
        t2=b2.decode('utf-8','replace') if st2!=-1 else ''
        A=anchors(t,fin); Z=anchors(t2,fin2) if st2==200 else set()
        new={u for u in A-Z if q.lower() not in u.lower() or True}
        new={u for u in new if urllib.parse.quote(ent).lower() not in urllib.parse.urlsplit(u).query.lower()}
        pre,n=prefix(new); zhit=0
        for p_,n_ in prefixes(new):
            z_=sum(1 for u in Z if urllib.parse.urlsplit(u).path.startswith(p_))
            if n_>=3 and z_==0: pre,n,zhit=p_,n_,0; break
        else:
            zhit=sum(1 for u in Z if pre and urllib.parse.urlsplit(u).path.startswith(pre))
        if pre and n>=3 and zhit==0 and st2 in(200,404):
            return (id,'HTML_RESULTS','entity %r: %d result links under %s, impossible entity (HTTP %s) 0'%(ent,n,pre,st2),pre,n,len(b),fin)
        best=best or (id,'HTML_NO_RESULTS','entity %r: %d anchors, %d not on the impossible-entity page (HTTP %s), best prefix %s x%d with %d on the impossible page'%(ent,len(A),len(new),st2,pre,n,zhit),'',n,len(b),fin)
    return best
rows=[l.rstrip('\n').split('\t') for l in open(sys.argv[1]) if l.strip()]
with cf.ThreadPoolExecutor(int(sys.argv[3]) if len(sys.argv)>3 else 10) as ex, open(sys.argv[2],'w') as f:
    for r in ex.map(one,rows):
        f.write('\t'.join(str(x).replace('\t',' ').replace('\n',' ') for x in r)+'\n'); f.flush()
