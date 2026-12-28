#!/usr/bin/env python3
from pathlib import Path
import argparse,fcntl,glob,hashlib,re,serial,struct,time,zlib
def require(ok,msg):
 if not ok: raise RuntimeError(msg)
def device():
 p=glob.glob(f'/dev/serial/by-id/*GX12*{serial_id}-if00')
 if len(p)!=1:return None
 d=Path('/sys/class/tty',Path(p[0]).resolve().name,'device').resolve().parent
 if not (d/'serial').exists():return None
 if (d/'serial').read_text().strip()!=serial_id or (d/'idProduct').read_text().strip()!='5740':return None
 return (p[0],d.name,(d/'devnum').read_text().strip())
def link():
 return serial.Serial(device()[0],115200,timeout=3,write_timeout=5,exclusive=True)
def cmd(s,c,data=b''):
 s.write(c.encode()+b'\n'+data)
 r=s.read_until(b'> ',2048)
 require(r.endswith(b'> ') and c.encode() in r,repr(r[:200]))
 return r.decode(errors='replace').replace('\r','').strip()
def status(s,n):
 b=cmd(s,'set bench');print(b)
 m=re.search(r'ETXBIN1 board=gx12 rev=([0-9a-f]{8}) model=MODEL01 usb_serial=1 vcp_cli=1 throttle_warning=0',b)
 require(m,'USB, model or firmware mismatch')
 v=cmd(s,'binfo '+str(n));print(v)
 t=re.search(r'loader=([\da-f]{8}) app=([\da-f]{8}) result=(\d+)',v)
 require(t and t[1]==loader_crc,'unverified loader')
 return m[1],t[2],int(t[3])
def cycle(c):
 old=device()
 with link() as s:
  s.write(c.encode()+b'\n');s.flush()
  time.sleep(.15)
 start=time.monotonic()
 while time.monotonic()-start<45:
  try:
   new=device()
   if new and new[1]==old[1] and new[2]!=old[2]:
    time.sleep(1.3)
    print(c,'USB',old[2],'->',new[2],round(time.monotonic()-start,2),'s')
    return
  except OSError:pass
  time.sleep(.1)
 raise RuntimeError('no CLI re-enumeration')
def run(a):
 raw=a.bin.read_bytes()
 require(hashlib.sha256(raw).hexdigest()==a.sha256,'invalid digest')
 app=raw[32768:]
 require(4096<len(app)<=1048576-32768 and b'edgetx-gx12-' in app[:512],'board mismatch')
 sp,pc=struct.unpack_from('<II',app)
 require(sp==0x10010000 and pc&1 and 0x08008000<pc<0x08000000+len(raw),'vector mismatch')
 m=re.search(rb'ETXBIN1 board=gx12 rev=([0-9a-f]{8}) ',app)
 require(m and b'bput\0' in app and b'binfo\0' in app,'missing lifecycle')
 rev=m[1].decode()
 payload=app+b'\xff'*(-len(app)%4096)
 crc='%08x'%zlib.crc32(payload)
 target='%08x'%zlib.crc32(app)
 print('target',rev,'app',len(app),target,'padded',len(payload),crc)
 with link() as s:
  old=status(s,len(app))
  if a.mode=='status':return
  if a.mode!='reboot':
   for i in range(0,len(payload),4096):
    block=payload[i:i+4096]
    v=cmd(s,'bput %d %d'%(i,len(block)),block)
    require('OK 4096' in v,v)
    if not i%65536:print('staged',i+len(block))
 if a.mode=='reboot':
  cycle('reboot')
  with link() as s:require(status(s,len(app))[:2]==old[:2],'changed after reboot')
  return
 cycle('reboot check 0x'+crc)
 with link() as s:require(status(s,len(app))==(*old[:2],2),'read-only preflight failed')
 print('PASS loader CRC check, application unchanged')
 if a.mode=='update':
  cycle('reboot bin 0x'+crc)
  with link() as s:
   require(status(s,len(app))==(rev,target,3),'write verification failed')
   print(cmd(s,'ls /FIRMWARE'))
  print('PASS loader unchanged and application CRC verified')
if __name__=='__main__':
 p=argparse.ArgumentParser()
 p.add_argument('mode',choices=['status','reboot','check','update'])
 p.add_argument('bin',type=Path);p.add_argument('sha256')
 with open(Path(__file__).with_suffix('.lock'),'a') as lock:
  fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
  p.add_argument('--serial',required=True)
  p.add_argument('--loader-crc',required=True)
  args=p.parse_args()
  serial_id,loader_crc=args.serial,args.loader_crc
  require(re.fullmatch(r'[A-Fa-f0-9]{12}',serial_id),'serial')
  require(re.fullmatch(r'[a-f0-9]{8}',loader_crc),'loader CRC')
  run(args)
