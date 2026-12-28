import sys,time,pathlib,zlib,hashlib
D=pathlib.Path(sys.argv[1]).resolve()
import re,gx12
from gx12 import link,cmd,status,require
gx12.serial_id,gx12.loader_crc=sys.argv[2:4]
require(re.fullmatch(r'[A-Fa-f0-9]{12}',gx12.serial_id),'serial')
require(re.fullmatch(r'[a-f0-9]{8}',gx12.loader_crc),'loader CRC')
b=(D/'GX12.bin').read_bytes()
require(hashlib.sha256(b).hexdigest()==(D/'SHA256SUMS').read_text().split()[0],'image digest')
app=b[32768:]
with link() as s:
 require(status(s,len(app))==((D/'COMMIT').read_text()[:8],'%08x'%zlib.crc32(app),3),'revision')
 for i,mode in enumerate(['start','tiles','tiles','tiles','start']):
  require('ARMED' in cmd(s,'mono '+mode),'arm')
  time.sleep(6.8)
  for attempt in range(15):
   s.write(b'mono read\n')
   data=s.read_until(b'> ',20000).decode()
   if 'BUSY' not in data:break
   time.sleep(1)
  name=mode+str(i)
  (D/(name+'.txt')).write_text(data)
  k='T ' if mode=='tiles' else 'F '
  rows=[list(map(int,l.split()[1:])) for l in data.splitlines() if l.startswith(k)]
  print(name,len(rows),data.splitlines()[1],flush=True)
  require(len(rows)==128 and all(len(r)==(7 if mode=='tiles' else 11) for r in rows),'frame count')
  if mode=='tiles':
   print([(r[3],r[4],r[5]) for r in rows[8::10]],flush=True)
   require(all(r[4:6]==[76800,10] for r in rows),'full refresh')
  time.sleep(.5)
