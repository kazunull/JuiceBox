import json,sys,struct,time,subprocess
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
from build_cover_index import key,artwork,make_index
from build_cover_pack import fetch_thumbnail,hash_url,ART
root=Path('assets/images')
work=Path('build/io226');work.mkdir(exist_ok=True)
def get(url,name):
 p=work/(name+'.json')
 if not p.exists():
  raw=subprocess.check_output(['curl.exe','-fsSL','--retry','3',url])
  obj=json.loads(raw)
  p.write_bytes(raw)
 return json.loads(p.read_bytes())
def pages(endpoint):
 result=[];url='https://juicewrld.io/api/v1/'+endpoint+'?limit=200'
 while url:
  d=get(url,endpoint+str(len(result)));result+=d['data'];url=d.get('meta',{}).get('next')
 print(endpoint,len(result),flush=True);return result
songs=pages('songs')
covers=pages('covers')
projects=pages('projects')
idx=make_index(songs,[c for c in covers if (c.get('width') or 0)<=2048],projects,[],[])
for item in projects:
 if artwork(item.get('cover')): idx['P:'+key(item['name'])]=('S',artwork(item['cover']))
for s in songs:
 name=artwork(s.get('cover'))
 if name: idx.setdefault('I:'+s['id'],('S',name))
 if 'I:'+s['id'] in idx:idx.setdefault('T:'+key(s['title']),idx['I:'+s['id']])
raw=(root/'cover-thumbs.bin').read_bytes()
old={h:raw[o:o+n] for h,o,n in struct.iter_unpack('<QII',raw[8:8+16*struct.unpack_from('<I',raw,4)[0]])}
MEDIA='https://juicewrld.io/media/'
for song in songs:
 u=song.get('cover') or ''
 if u.startswith(MEDIA):
  val=('S',u.removeprefix('https://juicewrld.io/'))
  idx.setdefault('I:'+song['id'],val)
  idx.setdefault('T:'+key(song['title']),val)
def source(v):
 return ('https://juicewrld.io/' if v.startswith('media/') else ART)+v
urls={source(v) for _,v in idx.values()}
def load(u):
 h=hash_url(u);p=work/(str(h)+'.jpg')
 if h in old:return old[h]
 if p.exists():return p.read_bytes()
 b=fetch_thumbnail(u)
 if b:p.write_bytes(b)
 return b
print('images',len(urls),'new',sum(hash_url(u) not in old for u in urls),flush=True)
with ThreadPoolExecutor(6) as pool:data={hash_url(u):b for u,b in zip(urls,pool.map(load,urls)) if b}
for s in songs:
 k='I:'+s['id']
 if k in idx and hash_url(source(idx[k][1])) in data:continue
 if artwork(s.get('cover')):
  b=load(s['cover'])
  if b:data[hash_url(s['cover'])]=b;idx[k]=('S',artwork(s['cover']))
idx={k:v for k,v in idx.items() if hash_url(source(v[1])) in data}
print('covered',sum('I:'+s['id'] in idx for s in songs),'of',len(songs),flush=True)
(root/'cover-index.tsv').write_bytes(''.join(f'{k}\t{a}\t{v}\n' for k,(a,v) in sorted(idx.items())).encode())
with (root/'cover-thumbs.bin').open('wb') as f:
 f.write(struct.pack('<4sI',b'JBC1',len(data)));off=8+16*len(data)
 for h,b in sorted(data.items()):f.write(struct.pack('<QII',h,off,len(b)));off+=len(b)
 for h,b in sorted(data.items()):f.write(b)
(root/'vault-home.json').write_bytes(json.dumps([{k:s.get(k) for k in ('id','title','status','era','versionLabel','dates','duration')} for s in songs],separators=(',',':'),ensure_ascii=False).encode())
