#include "gui/colorlcd/panel_damage.h"
#include "render_probe.h"
#include <atomic>
unsigned dmaProbeMode;
static unsigned requestedDmaMode;
static unsigned requestedOverdraw, overdraw = 3;
extern "C" int rp_overdraw(unsigned bit){return overdraw & bit;}
uint32_t dmaStats[6];
namespace renderprobe {
constexpr unsigned N=300,F=70;
struct Sample{uint32_t v[F];};
static Sample samples[N] __attribute__((section(".sdram"),aligned(32)));
static std::atomic<int> state{0};
static unsigned n,mode;static uint32_t started,beginCpu,beginTime;
static volatile uint32_t lastmix,mc,maxgap,mingap,busy,gaps[10],submitted,irqsum,irqmax,irqn;
static Sample *cur;
struct WidgetStat {
 const void *key;
 char name[32];
 unsigned zone, calls, total, peak;
};
static WidgetStat stats[24];
}
using namespace renderprobe;
extern "C" uint32_t rp_time(){return DWT->CYCCNT;}
extern "C" uint32_t rp_task(){return ulTaskGetRunTimeCounter(xTaskGetCurrentTaskHandle());}
extern "C" int rp_detail(){return cur && mode!=3 && mode!=4;}
extern "C" void rp_count(unsigned i,unsigned x){if(cur)cur->v[i]+=x;}
extern "C" void rp_widget(const void *key,const char *name,unsigned zone,unsigned elapsed){
 if(!cur)return;
 for(auto &w:stats){
  if(!w.key){
   w.key=key;
   strncpy(w.name,name,sizeof(w.name)-1);
   w.zone=zone;
  }
  if(w.key==key){
   w.calls++; w.total+=elapsed;
   if(w.peak<elapsed)w.peak=elapsed;
   return;
  }
 }
}
extern "C" void rp_mix(uint32_t t){
 if(state.load()!=2)return;
 if(lastmix){unsigned d=t-lastmix;mc++;if(d>maxgap)maxgap=d;if(d<mingap)mingap=d;
 unsigned k=d<900?0:d<950?1:d<990?2:d<=1010?3:d<=1050?4:d<=1100?5:d<=1250?6:d<=1500?7:d<=2000?8:9;
 gaps[k]++;}
 lastmix=t;if(DMA2D->CR & DMA2D_CR_START)busy++;
}
extern "C" void rp_submit(){if(cur){submitted=rp_time();rp_count(29,1);}}
extern "C" void rp_irq(){if(submitted && state.load()==2){
 unsigned d=rp_time()-submitted;submitted=0;irqn++;irqsum+=d;if(d>irqmax)irqmax=d;}}
static const uint16_t *previousFrame;
extern "C" void rp_compare(const uint16_t *buffer){
 if(!cur || requestedOverdraw!=4)return;
 if(previousFrame && previousFrame!=buffer){
   unsigned different=0;
   for(unsigned i=0;i<LCD_W*LCD_H;++i)different+=buffer[i]!=previousFrame[i];
   cur->v[66]=LCD_W*LCD_H;
   cur->v[67]=different;
 }
 previousFrame=buffer;
}
extern "C" void rp_startloop(){
 if(state.load()==1){
  mc=maxgap=lastmix=busy=irqsum=irqmax=irqn=submitted=0;mingap=0xffffffff;
  for(auto &g:gaps)g=0;
  memset(stats,0,sizeof(stats));
  // Switch at a frame boundary on the UI task, never mid-transfer from CLI.
  memset(dmaStats,0,sizeof(dmaStats));
  dmaProbeMode=requestedDmaMode;
  if (dmaProbeMode != 7) panelResetDamage();
  overdraw=requestedOverdraw;previousFrame=nullptr;
  n=0;started=portGET_RUN_TIME_COUNTER_VALUE();state.store(2);
 }
 if(state.load()!=2)return;
 if(requestedOverdraw==4)overdraw=(n&1)?3:0;
 cur=&samples[n];memset(cur,0,sizeof(*cur));
 beginTime=rp_time();beginCpu=rp_task();cur->v[0]=portGET_RUN_TIME_COUNTER_VALUE()-started;
}
extern "C" void rp_endloop(){
 if(!cur)return;
 cur->v[1]=rp_time()-beginTime;cur->v[2]=rp_task()-beginCpu;
 cur=nullptr;
 if(++n==N || portGET_RUN_TIME_COUNTER_VALUE()-started>=8000000){rp_screen(mode,n,1);if (dmaProbeMode == 8) panelResetDamage();dmaProbeMode=0;overdraw=3;state.store(3);}
}
extern "C" void rp_invalidate(){
 if(!cur)return;
 rp_screen(mode,n,0);if(mode==1||mode==4||mode==6||mode==8)lv_obj_invalidate(lv_scr_act());
 if(mode==2){lv_area_t a={0,200,799,239};_lv_inv_area(lv_disp_get_default(),&a);}
}
static int cliProbe(const char **argv){
 if(state.load()==1||state.load()==2){cliSerialPrint("Busy");return 0;}
 if(!argv[1]||argv[1][0]<'0'||argv[1][0]>'8'){cliSerialPrint("probe 0 idle 1 full 2 band 3 light 4 lightfull 5-6 menu 7-8 channels. Suffix u staged without tile reuse, b original copy, k verify panel, s SW, v verify, c copy, f fill");return 0;}
 if(state.load()==3 && argv[1][1]=='r')goto dump;
 requestedOverdraw=argv[1][1]=='p'?4:argv[1][1]=='s'?0:argv[1][1]=='w'?1:argv[1][1]=='t'?2:3;
 switch (argv[1][1]) {
   case 'b': requestedDmaMode=6; break;
   case 'k': requestedDmaMode=7; break;
   case 'u': requestedDmaMode=8; break;
   case 's': requestedDmaMode=1; break; // software
   case 'v': requestedDmaMode=3; break; // check each DMA output
   case 'f': requestedDmaMode=4; break; // fills alone
   case 'c': requestedDmaMode=5; break; // copies alone
   default: requestedDmaMode=2;
 }
 mode=argv[1][0]-'0'; state.store(1);
 for(int i=0;i<1300 && state.load()!=3;i++)vTaskDelay(pdMS_TO_TICKS(10));
 if(state.load()!=3){cliSerialPrint("Probe timeout");return 0;}
dump:
 cliSerialPrint("RP %u %u %lu %lu %lu %lu %lu",mode,n,(unsigned long)SystemCoreClock,(unsigned long)mc,(unsigned long)mingap,(unsigned long)maxgap,(unsigned long)busy);
 cliSerialPrint("DMA %lu %lu %lu %lu %lu %lu",dmaStats[0],dmaStats[1],dmaStats[2],dmaStats[3],dmaStats[4],dmaStats[5]);
 cliSerialPrint("IRQ %lu %lu %lu",(unsigned long)irqn,(unsigned long)irqsum,(unsigned long)irqmax);
 for(int j=0;j<10;j++)cliSerialPrint("G %d %lu",j,(unsigned long)gaps[j]);
 for(auto &w:stats)if(w.key){
  vTaskDelay(5);
  cliSerialPrint("W %u %u %u %u %s",w.zone,w.calls,w.total,w.peak,w.name);
 }
 for(unsigned i=0;i<n;i++){
  for(unsigned j=0;j<F;j+=10){
   cliSerialPrintf("D %u %u",i,j);
   for(unsigned k=j;k<j+10 && k<F;k++)cliSerialPrintf(" %lu",(unsigned long)samples[i].v[k]);
   cliSerialCrlf();vTaskDelay(5);
  }

 }
 cliSerialPrint("ENDRP");return 0;
}
