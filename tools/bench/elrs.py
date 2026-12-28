import serial,os,time,pathlib,struct,re,sys
from PIL import Image
if not __debug__ or len(sys.argv) != 3:
 raise SystemExit("python elrs.py PORT NEW_DIRECTORY")
path=sys.argv[1]
out=pathlib.Path(sys.argv[2])
out.mkdir(parents=True)
os.chdir(out)
s=serial.Serial(path,115200,timeout=.15,write_timeout=1,exclusive=True)
start=time.monotonic()
def cmd(q):
 s.reset_input_buffer();s.write((q+'\n').encode());t=time.monotonic();d=b''
 while not d.endswith(b'\n> ') and time.monotonic()-t<6:
  d+=s.read_until(b'\n> ',8192)
 assert d.endswith(b'\n> '),d[:140]
 msg=d.decode(errors='replace').replace('\r','')
 print(round(time.monotonic()-start,3),msg,flush=True)
 return msg
def snap(name):
 assert 'frozen=1' in cmd('probe elrssnap')
 buf=bytearray()
 for y in range(480):
  for attempt in range(12):
   s.reset_input_buffer()
   s.write(('probe row %d\n'%y).encode())
   data=s.read_until(b'\n> ',size=10000).replace(b'\r',b'').split(b'\n')
   if len(data)<3 or not re.fullmatch(b'(?:[0-9a-f]{8})+',data[1]):continue
   pairs=list(struct.iter_unpack('>HH',bytes.fromhex(data[1].decode())))
   if sum(n for n,c in pairs)!=800:continue
   buf.extend(b''.join(struct.pack('<H',c)*n for n,c in pairs))
   break
  else:raise RuntimeError(('missing row',y))
 Image.frombytes('RGB',(800,480),bytes(buf),'raw','BGR;16').save(name+'.png')
 cmd('probe elrslive')
assert "model=MODEL01 usb_serial=1 vcp_cli=1 throttle_warning=0" in cmd("set bench")
assert " LVGL " in cmd("probe version")
assert "active=0" in cmd("probe elrs")
try:
 assert 'active=0'  in cmd('probe elrsreset')
 time.sleep(4);cmd('probe elrs')
 for cycle in [1,2]:
  assert 'active=1' in cmd('probe elrsopen')
  for duration in [.5,1,2,4]:
   time.sleep(duration)
   a=cmd('probe elrs')
   assert 'active=1' in a
  if cycle==1:
   snap('initial')
   cmd('probe elrsnext');time.sleep(1)
   snap('next')
   cmd('probe elrsprev');time.sleep(1)
   snap('back')
  cmd('probe elrsexit');time.sleep(1)
  if 'active=1' in cmd('probe elrs'):
   cmd('probe elrsclose');time.sleep(1)
  time.sleep(4)
  assert 'active=0' in cmd('probe elrs')
finally:
 cmd('probe elrslive')
 if 'active=1' in cmd('probe elrs'):cmd('probe elrsclose')
 s.close()
