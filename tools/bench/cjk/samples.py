import pickle,gen
data=pickle.load(open('data','rb'))
with open('gx/set.h','w') as f:
 print('typedef struct {const uint8_t *bits;const lv_font_fmt_txt_glyph_dsc_t *ds;unsigned size;} face;',file=f)
 rows=[]
 for l,lang in enumerate(data):
  for k,face in enumerate(lang):
   choose=[face[len(face)*(i+1)//13] for i in range(12)]
   for c in range(2):
    name='f%d_%d_%d'%(l,k,c);ds=['{0}'];bits=b''
    for w,h,*b in choose:
     assert w and h and w<=34 and h<=34
     ds.append('{.bitmap_index=%d,.adv_w=%d,.box_w=%d,.box_h=%d}'%(len(bits),16*[17,17,10,14,25,33][k],w,h))
     bits+=b[c]
    print('static const uint8_t %s[]={%s};'%(name,gen.array(bits)),file=f)
    print('static const lv_font_fmt_txt_glyph_dsc_t %sd[]={%s};'%(name,','.join(ds)),file=f)
    rows.append('{%s,%sd,sizeof(%s)}'%(name,name,name))
 print('static const face faces[]={'+','.join(rows)+'};',file=f)
