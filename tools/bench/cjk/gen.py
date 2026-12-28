import re,struct,itertools,lz4.block as l
from pathlib import Path
def encode(p):
 bits=''
 for v,a in itertools.groupby(p):
  n=len(list(a))
  while n:
   k=min(75,n);n-=k
   bits+=v*min(2,k)
   if k>=13:bits+='1'*11+format(k-12,'06b')
   elif k>=2:bits+='1'*(k-2)+'0'
 bits+='0'*(-len(bits)%8)
 return int(bits,2).to_bytes(len(bits)//8,'big') if bits else b''
def array(b):
 return '\n'+''.join('0x%02x,'%x+('\n' if i%16==15 else '') for i,x in enumerate(b))+'\n'
def gen(lang,face):
 f=Path('radio/src/fonts/lvgl/std/lv_font_'+lang+'_'+face+'.c')
 s=(Path('stock/src')/f).read_text()
 std=face=='STD'
 i=s.index('{',s.index('glyph_bitmap[]' if std else 'lz4FontData[]'))+1;j=s.index('};',i)
 b=bytes(int(x,16) for x in re.findall(r'0x([a-fA-F0-9]+)',s[i:j]))
 if std:
  ds=[tuple(map(int,x)) for x in re.findall(r'bitmap_index = (\d+).*?box_w = (\d+), .box_h = (\d+)',s)]
 else:
  field=lambda k:int(re.search(r'\.'+k+r' = (\d+)',s)[1])
  a=l.decompress(b,uncompressed_size=field('uncomp_size'))
  off=field('glyph_bitmap');hdr=bytearray(a[:off]);b=a[off:]
  end=field("class_pair_values") or len(a);tail=a[end:];b=a[off:end]
  ds=[(q&0xfffff,w,h) for q,w,h in struct.iter_unpack('<IBBxx',hdr[:field('unicode_list')])]
 out=bytearray();idx=[];samples=[]
 assert len(ds)>350
 for n,(pos,w,h) in enumerate(ds):
  assert pos+(w*h+1)//2==(ds[n+1][0] if n+1<len(ds) else len(b)),(lang,face,n,pos,w,h,len(b))
  idx.append(len(out))
  if not std:struct.pack_into('<I',hdr,8*n,(struct.unpack_from('<I',hdr,8*n)[0]&0xfff00000)|len(out))
  raw=b[pos:pos+(w*h+1)//2];p=raw.hex()[:w*h];c=encode([format(int(x,16),'04b') for x in p]);out.extend(c)
  samples.append((w,h,raw,c))
 if std:
  it=iter(idx)
  t=re.sub(r'bitmap_index = \d+',lambda m:'bitmap_index = '+str(next(it)),s[j:]);assert next(it,None)==None
  t=t.replace('.bitmap_format = 0','.bitmap_format = 2')
  res=s[:i]+array(out)+t
  (Path('std/src')/f).write_text(res)
 else:
  block=hdr+out+tail
  packed=l.compress(block,mode='high_compression',compression=12,store_size=False)
  assert l.decompress(packed,uncompressed_size=len(block))==block
  t=s[j:].replace('.bitmap_format = 0','.bitmap_format = 2')
  if tail:
   for key in ("class_pair_values","left_class_mapping","right_class_mapping"): t=t.replace("."+key+" = "+str(field(key))+",","."+key+" = "+str(field(key)+len(out)-len(b))+",")
  for k,val in [('uncomp_size',len(block)),('comp_size',len(packed)),('lvglFontBufSize',field('lvglFontBufSize')+len(block)-len(a))]:
   t=re.sub(r'\.'+k+r' = \d+','.'+k+' = '+str(val),t)
  res=s[:i]+array(packed)+t
 (Path('all/src')/f).write_text(res)
 print(lang,face,len(ds),len(b),len(out),flush=True)
 return samples
if __name__=='__main__':
 import pickle
 pickle.dump([[gen(l,f) for f in ['STD','bold_STD','XXS','XS','L','bold_XL']] for l in ['cn','tw','jp']],open('data','wb'))
