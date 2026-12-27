from pathlib import Path
import sys,re
root=Path(__file__).resolve().parent
p=Path(sys.argv[1]).resolve()
s=p.read_text()
def edit(a,b):
 global s
 assert a in s,a
 s=s.replace(a,b)
if p.name=='lv_refr.c':
 s='#include <lvgl/lvgl.h>\n'+s
 edit('lv_event_send(obj, LV_EVENT_DRAW_MAIN_BEGIN, draw_ctx);',
      '''{ RP_SCOPE(obj->class_p == &lv_label_class ? 90 :
                  obj->class_p == &lv_img_class ? 91 :
                  obj->class_p == &lv_obj_class ? 92 : 93, NULL);
        lv_event_send(obj, LV_EVENT_DRAW_MAIN_BEGIN, draw_ctx);''')
 edit('lv_event_send(obj, LV_EVENT_DRAW_MAIN_END, draw_ctx);',
      'lv_event_send(obj, LV_EVENT_DRAW_MAIN_END, draw_ctx); }')
 for target,arg in [('obj','draw_ctx'),('parent','(void *)draw_ctx')]:
  for part in ['BEGIN','END']:
   line=f'lv_event_send({target}, LV_EVENT_DRAW_POST_{part}, {arg});'
   edit(line, '{ RP_SCOPE(94, NULL); '+line if part=='BEGIN' else line+' }')
 edit('if(suc == false)  return;', 'if(suc == false)  return; rp_count(9,lv_area_get_size(&com_area));rp_count(10,1);')
 edit('/*Refresh the screen\'s layout if required*/','uint32_t layout=rp_time(),lt=rp_task();')
 edit('void refr_obj(lv_draw_ctx_t * draw_ctx, lv_obj_t * obj)\n{', 'void refr_obj(lv_draw_ctx_t * draw_ctx, lv_obj_t * obj)\n{ RP_SCOPE(0, obj);')
 edit('    refr_sync_areas();' ,'    rp_count(11,rp_time()-layout);rp_count(12,rp_task()-lt); RP_BLOCK(13,refr_sync_areas());')
 edit('    refr_invalid_areas();','    RP_BLOCK(15,{ RP_SCOPE(70, NULL); refr_invalid_areas(); });')
 edit('            refr_area(&disp_refr->inv_areas[i]);','            rp_count(55,disp_refr->inv_areas[i].x1);rp_count(56,disp_refr->inv_areas[i].y1);rp_count(57,lv_area_get_width(&disp_refr->inv_areas[i]));rp_count(58,lv_area_get_height(&disp_refr->inv_areas[i]));rp_count(17,lv_area_get_size(&disp_refr->inv_areas[i]));rp_count(18,1); refr_area(&disp_refr->inv_areas[i]);')
 edit('        disp_refr->driver->draw_ctx->buffer_copy(', '        rp_count(19,lv_area_get_size(sync_area));disp_refr->driver->draw_ctx->buffer_copy(')
 s=re.sub(r'while\(draw_buf->flushing\) \{[^}]*\}',lambda m:'RP_BLOCK(30,{ RP_SCOPE(83, NULL); '+m.group()+' });',s)
else:
 fn,idx={'lv_draw_label.c':('lv_draw_label',20),'lv_draw_sw_letter.c':('lv_draw_sw_letter',22),'lv_draw_sw_rect.c':('lv_draw_sw_rect',24),'lv_draw_img.c':('lv_draw_img',26),'lv_draw_sw_blend.c':('lv_draw_sw_blend_basic',36)}[p.name]
 s,num=re.subn(r'\b'+fn+r'\([^;{}]*\)\s*\{',lambda m:m.group()+' RP_OP('+str(idx)+');',s)
 assert num==1
 if idx != 36:
  edit('RP_OP('+str(idx)+');','RP_OP('+str(idx)+'); RP_SCOPE('+str(71+(idx-20)//2)+', NULL);')
 if p.name=='lv_draw_sw_blend.c':
  edit('    lv_area_move(&blend_area,', """    RP_SCOPE(mask ? (src_buf ? 78 : 77) :
             (dsc->opa < LV_OPA_MAX || dsc->blend_mode != LV_BLEND_MODE_NORMAL) ?
             79 : (src_buf ? 81 : 80), NULL);
    if(!mask && dsc->opa >= LV_OPA_MAX && dsc->blend_mode == LV_BLEND_MODE_NORMAL) {
        uint32_t pixels = lv_area_get_size(&blend_area);
        rp_count(src_buf ? 63 : 62, pixels);
        if(pixels == 800u * 480u) rp_count(src_buf ? 65 : 64, 1);
    }
    lv_area_move(&blend_area,""")
s=re.sub(r'(#\s*include\s*")([^"]+)"',lambda m:m[1]+str((p.parent/m[2]).resolve())+'"' if (p.parent/m[2]).exists() else m[0],s)
Path(sys.argv[2]).write_text('#include "render_probe.h"\n'+s)
