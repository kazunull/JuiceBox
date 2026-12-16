"""Resolve only Vault titles to the allowed audio transport. Never display archive-only files."""
from pathlib import Path
import json,re,sys
from collections import defaultdict
from build_cover_index import key
assets=Path('assets/images')
tracks=json.loads(Path(sys.argv[1]).read_bytes())['items']
songs=json.loads((assets/'vault-home.json').read_bytes())
index=defaultdict(list)
def norm(t):
 return key(re.sub(r'[(\[]feat\.?(?:uring)? |[(\[]with |[(\[]ft\. ', '(',t,flags=re.I))
for t in tracks:
 path=t['path']
 if path.startswith(('Compilation/1. Released Discography/','Compilation/2. Unreleased Discography/','Compilation/3. Misc. Discography/','Session Edits/','Original Files/')) and path.lower().endswith(('.mp3','.wav')) and t['size']>0:
  index[norm(Path(path).stem)].append(t)
def rank(t,rel):
 path=t['path']
 return (path.startswith('Compilation/1.')!=rel,not path.startswith('Compilation/'),not path.endswith('.mp3'))
choices={}
for song in songs:
 rel=song['status']=='released'
 title=song['title']
 for priority,name in enumerate([title,re.sub(r'\s*\((?:feat\.|with) [^()]+\)$','',title,flags=re.I)]):
  candidates=index.get(norm(name),[])
  if not candidates:continue
  t=min(candidates,key=lambda x:rank(x,rel))
  path=t['path']
  score=(priority,rank(t,rel),key(Path(path).stem)!=key(title))
  if path not in choices or score<choices[path][0]:
   choices[path]=(score,dict(path=path,size=t['size'],title=title,id=song['id']))
  break
result=[v[1] for v in choices.values()]
assert len(result)>1000
print('Mapped audio',len(result))
(assets/'music-index.json').write_bytes(json.dumps({'items':result},ensure_ascii=False,separators=(',',':')).encode())
