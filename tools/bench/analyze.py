import csv,glob,statistics as st,math,collections,sys
cols='start_us loop_cyc loop_us system_cyc system_us ui_cyc ui_us timer_cyc timer_us requested_px invalidations layout_cyc layout_us sync_cyc sync_us paint_cyc paint_us painted_px regions synced_px label_cyc labels glyph_cyc glyphs rect_cyc rects img_cyc images clean_cyc flips wait_cyc wait_us dma_wait_cyc dma_clean_cyc dma_starts dma_px blend_cyc blends screen widgets_cyc widgets_us events_cyc events_us gc_cyc gc_us lua_cyc lua_us mainwin_cyc mainwin_us gui_cyc gui_us foreground_cyc foreground_us background_cyc background_us x y width height copy_cyc legacy_requests legacy_skips opaque_fill opaque_copy panel_fills panel_copies verified_px bad_copies slider_adc_plus4096 slider_y_plus1 other_us label_us glyph_us rect_us image_us panel_us fontalpha_us maskedsolid_us maskedimage_us opacity_us solid_us copy_us cache_us waitpaint_us subtree_us subother_us subfont_us subalpha_us subopaque_us subgraphics_us eventlabel_us eventimage_us eventbase_us eventcustom_us eventpost_us nlabel nimage nbase ncustom npost'.split()
def read(file):
 data=open(file).read().splitlines()
 rows=[]
 for line in data:
  if line.startswith('RP '): mode,n,hz,count,mn,mx,busy=map(int,line.split()[1:]);g=[]
  if line.startswith('IRQ '):irq,total,peak=map(int,line.split()[1:])
  if line.startswith('G '):g.append(int(line.split()[2]))
  if line.startswith('D '):
   i,j,*values=map(int,line.split()[1:])
   if j==0:rows.append([])
   assert i==len(rows)-1 and len(rows[i])==j
   rows[i]+=values
 assert len(rows)==n and all(len(r)==len(cols) for r in rows) and sum(g)==count
 a=[dict(zip(cols,r)) for r in rows]
 end=a[-1]['start_us']+a[-1]['loop_cyc']/(hz/1e6)
 frames=[r for r in a if r['flips']]
 def val(key,func=st.median,rs=frames):
  return round(func([r[key] for r in rs])/(hz/1000 if key.endswith('_cyc') else 1000 if key.endswith('_us') else 1),4) if rs else 0
 def p95(x):return sorted(x)[math.ceil(len(x)*.95)-1]
 res=dict(run=file[:-4],screen=collections.Counter(r['screen'] for r in a).most_common(1)[0][0],loops=n,seconds=round(end/1e6,3),frames=len(frames),flips_s=round(len(frames)*1e6/end,2),ui_pct=round(sum(r['ui_us'] for r in a)*100/end,2),mixer_intervals=count,mixer_min_us=mn,mixer_max_us=mx,dma_busy_samples=busy,irq_count=irq,irq_mean_ms=round(total*1000/hz/max(irq,1),3),irq_max_ms=round(peak*1000/hz,3))
 for k in cols[1:-1]:res[k.replace('_cyc','_wall_ms').replace('_us','_task_ms')]=val(k)
 for k in ['ui_cyc','ui_us','paint_cyc','paint_us','sync_us','wait_us']:res['p95_'+k.replace('_cyc','_wall_ms').replace('_us','_task_ms')]=val(k,p95)
 res['all_sync_task_ms']=val('sync_us',sum,a)
 res['all_ui_task_ms']=val('ui_us',sum,a)
 res['all_paint_task_ms']=val('paint_us',sum,a)
 res['all_layout_task_ms']=val('layout_us',sum,a)
 res['all_dma_starts']=sum(r['dma_starts'] for r in a)
 res.update({'gap_bin_'+str(i):x for i,x in enumerate(g)})
 print(file,collections.Counter(r['screen'] for r in a),len(frames),res['ui_pct'],*[val(k) for k in 'painted_px ui_cyc ui_us sync_us paint_us label_cyc glyph_cyc rect_cyc img_cyc wait_us'.split()],mn,mx)
 return res,a
with open('summary.csv','w',newline='') as out,open('loops.csv','w',newline='') as raw:
 w=None;rr=csv.writer(raw);rr.writerow(['run']+cols)
 for f in sorted(glob.glob('[0-8]*.txt')):
  r,a=read(f)
  if not w:w=csv.DictWriter(out,fieldnames=list(r));w.writeheader()
  w.writerow(r)
  for x in a:rr.writerow([f[:-4]]+list(x.values()))
