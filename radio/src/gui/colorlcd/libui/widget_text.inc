// EdgeTX immediate-mode text on synchronous direct RGB565 displays.
// Entries hold both sides of the blend so transparent text is never copied
// across a changed background. No LVGL object or draw-task pointers retained.
#include "../panel_damage.h"
extern pixel_t LCD_FIRST_FRAME_BUFFER[], LCD_SECOND_FRAME_BUFFER[];
namespace widgetText {
constexpr unsigned slots = 64, capacity = 2048;
struct Entry {
  const lv_font_t *font;
  int x,y;
  LcdFlags flags;
  lv_point_t size;
  lv_area_t area;
  char text[24];
};
static Entry entries[slots];
struct Pixels { uint16_t before[capacity], after[capacity]; };
static Pixels pixels[slots] __attribute__((section(".sdram"),aligned(32)));
static uint16_t scratch[capacity] __attribute__((aligned(32)));
static unsigned hand;
static bool recording, safe;
static lv_area_t bounds;
static unsigned mode=1, hits, misses, bad, clipped;
static bool contains(const lv_area_t& a,const lv_area_t& b)
{
  return a.x1<=b.x1 && a.y1<=b.y1 && a.x2>=b.x2 && a.y2>=b.y2;
}
void damage(const lv_area_t& area)
{
  if(recording && !contains(bounds,area)) safe=false;
}
void reset() { for(auto& e:entries)e.font=nullptr; }
void start(unsigned m) { mode=m; hits=misses=bad=clipped=0;reset(); }
void report(unsigned *out)
{
  out[0]=hits;out[1]=misses;out[2]=bad;out[3]=clipped;
}
static void transfer(uint16_t *screen,const lv_area_t& a,bool write)
{
  unsigned w=lv_area_get_width(&a);
  auto p=scratch;
  for(int y=a.y1;y<=a.y2;++y,p+=w) {
    auto line=screen+y*LCD_W+a.x1;
    if(write) memcpy(line,p,w*2);
    else memcpy(p,line,w*2);
  }
}
static bool draw(lv_layer_t *layer,lv_draw_label_dsc_t& d,const char *text,
                 int x,int y,LcdFlags flags,lv_point_t& size)
{
  if(!mode || !layer || layer->parent || layer->draw_task_head || recording ||
     (flags & (CENTERED|RIGHT)) || !*text || !layer->draw_buf ||
     layer->buf_area.x1 || layer->buf_area.y1 ||
     layer->draw_buf->header.stride!=LCD_W*2 ||
     layer->color_format!=LV_COLOR_FORMAT_RGB565) return false;
  void *base=layer->draw_buf->data;
  if(base!=LCD_FIRST_FRAME_BUFFER && base!=LCD_SECOND_FRAME_BUFFER) return false;
  auto screen=static_cast<uint16_t*>(base);
  unsigned len=0;
  for(;text[len];++len)
    if(len>=sizeof(Entry::text)-1 || text[len]<' ' || text[len]>'~') return false;
  unsigned i=0;
  for(;i<slots;++i) {
    auto& e=entries[i];
    if(e.font==d.font && e.x==x && e.y==y && e.flags==flags &&
       !strcmp(e.text,text)) break;
  }
  if(i==slots) {
    lv_txt_get_size(&size,text,d.font,d.letter_space,d.line_space,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
  } else size=entries[i].size;
  if(size.x<=0 || size.y<=0) return false;
  lv_area_t coords{x,y,x+size.x-1,y+size.y-1};
  lv_area_t visible;
  if(!lv_area_intersect(&visible,&coords,&layer->_clip_area)) {
    ++clipped;
    return true;
  }
  // A partial invalidation must never expand the damage or poison a full entry.
  lv_area_t screenArea{0,0,LCD_W-1,LCD_H-1};
  lv_area_t a{x-2,y-1,coords.x2+2,coords.y2+1};
  if(!contains(screenArea,a) || !contains(layer->_clip_area,a) ||
     (unsigned)lv_area_get_width(&a)*lv_area_get_height(&a)>capacity) return false;
  unsigned bytes=2*lv_area_get_width(&a)*lv_area_get_height(&a);
  transfer(screen,a,false);
  if(i<slots && !memcmp(scratch,pixels[i].before,bytes)) {
    ++hits;
    if(mode==2) {
      lv_draw_label(layer,&d,&coords,text,nullptr);
      transfer(screen,a,false);
      if(memcmp(scratch,pixels[i].after,bytes)) { ++bad; entries[i].font=nullptr; }
    } else {
      memcpy(scratch,pixels[i].after,bytes);
      transfer(screen,a,true);
      panelDamage(base,&a);
    }
    return true;
  }
  ++misses;
  if(i==slots) i=hand++%slots;
  auto& e=entries[i];
  e.font=nullptr;
  memcpy(pixels[i].before,scratch,bytes);
  bounds=a;
  safe=true;
  recording=true;
  lv_draw_label(layer,&d,&coords,text,nullptr);
  recording=false;
  if(safe && !layer->draw_task_head) {
    transfer(screen,a,false);
    memcpy(pixels[i].after,scratch,bytes);
    e={d.font,x,y,flags,size,a,{}};
    memcpy(e.text,text,len+1);
  }
  return true;
}
}
