import csv,statistics as st,pathlib
from pathlib import Path
out=[]
for f in ['old9','8','9']:
 if not Path(f+'/loops.csv').exists():continue
 rows=list(csv.reader(open(f+'/loops.csv')))[1:]
 for tag in sorted(set(r[0][:2] for r in rows)):
  b=[r for r in rows if r[0].startswith(tag) and int(r[30])]
  if not b or not all(int(r[39])==1 for r in b):
   raise SystemExit(f'{f}/{tag}: expected home-screen frames')
  def agg(i):return st.median(int(r[i+1]) for r in b)
  d=dict(build=f,mode=tag,frames=len(b),fills=sum(int(r[67]) for r in b),errors=sum(int(r[68]) for r in b),tasks=agg(93))
  for i,k in enumerate('other traversal events creation finalize wallpaper dispatch software glyph_info bitmap cache bars'.split()):
   d[k+'_us']=agg(70+i)
  out.append(d)
if not out:raise SystemExit('Run analyze.py in 8 and 9 first')
with open('pipeline.csv','w',newline='') as h:
 w=csv.DictWriter(h,fieldnames=list(out[0]));w.writeheader();w.writerows(out)
print(Path('pipeline.csv').read_text())
