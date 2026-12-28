from pathlib import Path
from statistics import median
import csv
def rows(file,kind):
 return [[int(v) for v in l.split()[1:]] for l in Path(file).read_text().splitlines() if l.startswith(kind+' ')]
T=[]
for f in ['start0.txt','tiles1.txt','tiles2.txt','tiles3.txt','start4.txt']:
 a=rows(f,'M')[0]
 print(f,'intervals',a[0]-1,'range',a[2:4])
 if f.startswith('tiles'):
  t=rows(f,'T')
  assert len(t)==128 and all(x[4:6]==[76800,10] and x[3]>0 for x in t)
  T.append(t)
with open('timing.csv','w',newline='') as o:
 w=csv.writer(o,lineterminator='\n')
 w.writerow(['language','mode','samples','median_us','min_us','max_us','hash'])
 for i,l in enumerate(['CN','TW','JP']):
  hashes={r[6] for t in T for r in t[i*40:i*40+40]}
  assert len(hashes)==1 and 0 not in hashes
  for j,p in enumerate(['plain-A','plain-B','std','all']):
   n=40*i+10*j
   times=[r[3] for t in T for r in t[n+2:n+10]]
   row=[l,p,len(times),median(times),min(times),max(times),next(iter(hashes))]
   w.writerow(row);print(*row)
