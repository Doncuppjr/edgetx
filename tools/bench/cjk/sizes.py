from pathlib import Path
import re,hashlib,csv,subprocess
with open('flash.csv','w',newline='') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow(('lang','case','bin_bytes','delta','headroom','bss','sha256'))
 for lang in ['CN','TW','JP']:
  for p in ['stock','deflate','std','all','bare']:
   d=Path(p)/lang/'arm-none-eabi'
   log=Path(p,lang+'.log').read_text()
   if log.endswith('PASS\n'):
    data=(d/'firmware.bin').read_bytes()
    assert b'(46009f1e)' in data
    size=len(data)
    if p=='stock':ref=size
    bss=subprocess.check_output(['arm-none-eabi-size',d/'firmware.elf']).splitlines()[-1].split()[2].decode()
    row=[lang,p,size,size-ref,2097152-size,bss,hashlib.sha256(data).hexdigest()]
   else:
    m=re.search(r"region .FLASH. overflowed by (\d+) bytes",log)
    assert m,(p,lang,log[-200:])
    row=[lang,p,'link failed','',-int(m[1]),'','']
   print(*row[:-1]);w.writerow(row)
