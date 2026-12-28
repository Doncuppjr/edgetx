#include "lvgl.h"
#include <string.h>
#include "set.h"
extern uint32_t tile_us(void);
static uint16_t buf[480*16] LV_ATTRIBUTE_LARGE_RAM_ARRAY;
static uint8_t ram[15400] LV_ATTRIBUTE_LARGE_RAM_ARRAY;
static lv_display_t *disp;
static lv_obj_t *root,*labels[6];
static lv_font_t fonts[6];
static lv_font_fmt_txt_dsc_t fmt[6];
static const lv_font_fmt_txt_cmap_t cmap={.range_start=65,.range_length=12,.glyph_id_start=1,.type=LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY};
static uint32_t hash,us,px,n;
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *p){
 uint32_t start=tile_us(),count=(a->x2-a->x1+1)*(a->y2-a->y1+1);
 const uint16_t *q=(const uint16_t*)p;
 uint32_t h=hash;
 for(unsigned i=0;i<count;i++) h=(h^q[i])*16777619u;
 hash=h;px+=count;n++;lv_display_flush_ready(d);us+=tile_us()-start;
}
static void setup(void){
 lv_init();disp=lv_display_create(480,160);
 lv_display_set_color_format(disp,LV_COLOR_FORMAT_RGB565);
 lv_display_set_buffers(disp,buf,NULL,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
 lv_display_set_flush_cb(disp,flush);root=lv_display_get_screen_active(disp);
 lv_obj_remove_style_all(root);lv_obj_remove_flag(root,LV_OBJ_FLAG_SCROLLABLE);
 lv_obj_set_style_bg_color(root,lv_color_hex(0x102040),0);lv_obj_set_style_bg_opa(root,255,0);
 int y=0;
 for(int k=0;k<6;k++){
  int height=(int[]){20,20,13,17,28,36}[k];
  fonts[k]=(lv_font_t){.get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,.line_height=height,.dsc=&fmt[k]};
  lv_obj_t *o=labels[k]=lv_label_create(root);
  lv_obj_remove_style_all(o);lv_obj_set_size(o,480,height);lv_obj_set_pos(o,0,y);y+=height;
  lv_obj_set_style_text_color(o,lv_color_hex(0xffffff),0);
 }
}
void tile_measure(unsigned index,uint32_t *out){
 if(!disp)setup();
 unsigned mode=(index/10)%12,lang=mode/4,p=mode%4;
 if(index%10==0){
  unsigned used=0;
  for(int k=0;k<6;k++){
   unsigned c=(p==3 || (p==2 && k==0));
   face f=faces[(lang*6+k)*2+c];
   if(k){
    if(used+f.size>sizeof(ram)){out[0]=0;return;}
    memcpy(ram+used,f.bits,f.size);f.bits=ram+used;used+=f.size;
   }
   fmt[k]=(lv_font_fmt_txt_dsc_t){.glyph_bitmap=f.bits,.glyph_dsc=f.ds,.cmaps=&cmap,.cmap_num=1,.bpp=4,.bitmap_format=c?2:0};
   lv_obj_set_style_text_font(labels[k],&fonts[k],0);
   lv_label_set_text_static(labels[k],k?"ABCDEFGHIJKL":"ABCDEFGHIJKLABCDEFGHIJKL");
  }
 }
 lv_tick_inc(33);hash=2166136261u;px=n=us=0;
 uint32_t start=tile_us();lv_obj_invalidate(root);lv_refr_now(disp);
 out[0]=tile_us()-start-us;out[1]=px;out[2]=n;out[3]=hash;
}
