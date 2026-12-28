from gen import *
import shutil
root=Path('bare/src')
shutil.copytree('all/src',root,symlinks=True)
for f in (root/'radio/src/fonts/lvgl/std').glob('lv_font_*.c'):
 if not re.match('lv_font_(cn|tw|jp)_(bold_STD|XXS|XS|L|bold_XL).c$',f.name):continue
 s=f.read_text();i=s.index('{',s.index('lz4FontData[]'))+1;j=s.index('};',i)
 b=bytes(int(x,16) for x in re.findall(r'0x([a-fA-F0-9]+)',s[i:j]))
 a=l.decompress(b,uncompressed_size=int(re.search(r'\.uncomp_size = (\d+)',s)[1]))
 t=re.sub(r'\.comp_size = \d+',f'.comp_size = {len(a)}',s[j:])
 f.write_text(s[:i]+array(a)+t)
f=root/'radio/src/gui/colorlcd/fonts.cpp'
s=f.read_text()
assert s.count('    LZ4_decompress_safe(')==1
f.write_text(s.replace('    LZ4_decompress_safe(','''    if (etxFont->bitmap_format == 2 && etxFont->comp_size == etxFont->uncomp_size)
      memcpy(next, etxFont->compressed, etxFont->uncomp_size);
    else LZ4_decompress_safe('''))
