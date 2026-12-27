#include "lvgl.h"
#include <string.h>
#if LVGL_VERSION_MAJOR != EXPECT || LVGL_VERSION_PATCH != 1 || (EXPECT == 8 && LVGL_VERSION_MINOR != 4) || (EXPECT == 9 && LVGL_VERSION_MINOR != 6)
#error Unexpected LVGL version
#endif
#define W 480
#define H 272
#define ROWS 16
static uint16_t buf[W*ROWS] LV_ATTRIBUTE_LARGE_RAM_ARRAY;
static uint32_t pixels,signature,calls;
static lv_obj_t *root,*boxes[8],*labels[8];
#if LVGL_VERSION_MAJOR == 8
static lv_disp_drv_t drv;
static lv_disp_draw_buf_t draw;
static lv_disp_t *disp;
static void flush(lv_disp_drv_t *d,const lv_area_t *a,lv_color_t *p)
#else
static lv_display_t *disp;
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *p)
#endif
{
 int w=a->x2-a->x1+1,h=a->y2-a->y1+1;
 const uint16_t *rgb=(const uint16_t *)p;
 signature=signature*31+rgb[0]+rgb[w*h/2]+rgb[w*h-1];
 pixels+=w*h;
 calls++;
#if LVGL_VERSION_MAJOR == 8
 lv_disp_flush_ready(d);
#else
 lv_display_flush_ready(d);
#endif
}
static void setup(void){
 lv_init();
#if LVGL_VERSION_MAJOR == 8
 lv_disp_draw_buf_init(&draw,buf,NULL,W*ROWS);
 lv_disp_drv_init(&drv);drv.hor_res=W;drv.ver_res=H;drv.draw_buf=&draw;drv.flush_cb=flush;
 disp=lv_disp_drv_register(&drv);root=lv_disp_get_scr_act(disp);
#else
 disp=lv_display_create(W,H);
 lv_display_set_color_format(disp,LV_COLOR_FORMAT_RGB565);
 lv_display_set_buffers(disp,buf,NULL,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
 lv_display_set_flush_cb(disp,flush);root=lv_display_get_screen_active(disp);
#endif
 lv_obj_remove_style_all(root);
 lv_obj_set_style_bg_color(root,lv_color_hex(0x102040),0);
 lv_obj_set_style_bg_opa(root,255,0);
 lv_obj_clear_flag(root,LV_OBJ_FLAG_SCROLLABLE);
 for(int i=0;i<8;i++){
  lv_obj_t *b=boxes[i]=lv_obj_create(root);
  lv_obj_remove_style_all(b);lv_obj_clear_flag(b,LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(b,448,30);lv_obj_set_pos(b,16,i*34+2);
  lv_obj_set_style_bg_color(b,lv_color_hex(0x1678b0),0);
  lv_obj_set_style_bg_opa(b,255,0);
  lv_obj_t *l=labels[i]=lv_label_create(b);
  lv_obj_remove_style_all(l);lv_obj_set_style_text_font(l,&lv_font_montserrat_14,0);
  lv_obj_set_style_text_color(l,lv_color_hex(0xffffff),0);
  lv_label_set_text_static(l,"CH01    Aileron    Weight +100%    Offset 0    Curve 3");
  lv_obj_set_pos(l,8,6);
 }
}
extern uint32_t tile_us(void);
void tile_measure(unsigned index, uint32_t *out){
 int mode=index/16;
 if(!root)setup();
 if(index%16==0){
  for(int i=0;i<8;i++){
   lv_obj_t *b=boxes[i],*l=labels[i];
   if(!mode)lv_obj_add_flag(b,LV_OBJ_FLAG_HIDDEN);else lv_obj_clear_flag(b,LV_OBJ_FLAG_HIDDEN);
   if(mode<2)lv_obj_add_flag(l,LV_OBJ_FLAG_HIDDEN);else lv_obj_clear_flag(l,LV_OBJ_FLAG_HIDDEN);
   lv_obj_set_style_radius(b,mode>=4?10:0,0);
   lv_obj_set_style_bg_opa(b,mode>=3?128:255,0);
  }
 }
 lv_tick_inc(33);
 pixels=signature=calls=0;
 uint32_t start=tile_us();
 if(mode==5) lv_obj_invalidate(boxes[5]);
 else if(mode==6) lv_label_set_text_static(labels[5],index%2 ?
    "CH01    Aileron    Weight +101%    Offset 0    Curve 3" :
    "CH01    Aileron    Weight +100%    Offset 0    Curve 3");
 else if(mode!=7) lv_obj_invalidate(root);
 lv_refr_now(disp);
 out[0]=tile_us()-start;
 out[1]=pixels;
 out[2]=calls;
 out[3]=signature;
}
