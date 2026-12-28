#include "stamp.h"
#include "hal.h"
extern volatile uint32_t probeIrqPhase;
struct PhaseStats {
  uint32_t sum, peak, large, moved;
  void add(unsigned v, int delta) {
    sum += v;
    if (v > peak) peak = v;
    large += delta > 10 || delta < -10;
    moved += delta < 0 ? -delta : delta;
  }
};
static PhaseStats irqPhase, wakePhase;
static int prevIrq, prevWake;
static unsigned lateIrq, lateWake, lateOther, totalError;
#include "gui/colorlcd/panel_damage.h"
#include "render_probe.h"
#include <atomic>
#ifdef ETX_WIDGET_TEXT_PROBE
namespace widgetText { void start(unsigned); void report(uint32_t*); }
static unsigned requestedCache;
static std::atomic<unsigned> benchUntil{0};
static volatile uint32_t intervalSum;
bool renderBench1k()
{
  const auto until = benchUntil.load();
  return until && int32_t(until - timersGetMsTick()) > 0;
}
static void reportSync()
{
  const auto& sync = getModuleSyncStatus(INTERNAL_MODULE);
  cliSerialPrint("RF int=%u ext=%u crsf=%u elrs=%u valid=%u requested=%u lag=%d baud=%lu",
    unsigned(mixerSchedulerGetPeriod(INTERNAL_MODULE)),
    unsigned(mixerSchedulerGetPeriod(EXTERNAL_MODULE)),
    unsigned(isModuleCrossfire(INTERNAL_MODULE)), unsigned(isModuleELRS(INTERNAL_MODULE)),
    unsigned(sync.isValid()), unsigned(sync.refreshRate), int(sync.inputLag),
    (unsigned long)INT_CROSSFIRE_BAUDRATE);
}
#endif
unsigned dmaProbeMode;
char rpRowPage;
static unsigned requestedDmaMode;
static bool requestedStock, stockRenderer;
extern "C" int rp_stock_renderer(){return stockRenderer;}
static unsigned requestedOverdraw, overdraw = 3;
extern "C" int rp_overdraw(unsigned bit){return overdraw & bit;}
uint32_t dmaStats[6];
namespace renderprobe {
constexpr unsigned N=300,F=100;
struct Sample{uint32_t v[F];};
static Sample samples[N] __attribute__((section(".sdram"),aligned(32)));
static std::atomic<int> state{0};
static unsigned n,mode;static uint32_t started,beginCpu,beginTime;
static volatile uint32_t lastmix,mc,maxgap,mingap,busy,gaps[10],submitted,irqsum,irqmax,irqn;
static Sample *cur;
struct WidgetStat {
 const void *key;
 char name[32];
 unsigned zone, calls, total, peak, draws, paint[5], events[5], objects;
};
static WidgetStat stats[24];
}
using namespace renderprobe;
extern "C" uint32_t rp_time(){return DWT->CYCCNT;}
extern "C" uint32_t rp_task(){return ulTaskGetRunTimeCounter(xTaskGetCurrentTaskHandle());}
// Charge each task-clock interval once to the innermost paint operation.
// Widget ownership is an independent dimension, never an extra time bucket.
namespace {
unsigned op;
uint32_t stamp;
// Accumulate locally to avoid repeated SDRAM writes in the inner loops.
uint32_t bins[30];
WidgetStat *owner;

void charge()
{
  uint32_t now = rp_task();
  if (op) {
    uint32_t dt = now - stamp;
    bins[op - 70] += dt;
    if (op >= 90) {
      bins[0] += dt;  // drill-down within the other bucket
      if (owner) owner->events[op - 90] += dt;
    }
    if (owner) {
      unsigned group = op == 71 || op == 72 || op == 76 ? 1 :
                       op >= 77 && op <= 79 ? 2 :
                       op == 80 || op == 81 ? 3 :
                       op == 73 || op == 74 ? 4 : 0;
      owner->paint[group] += dt;
      bins[14] += dt;
      bins[15 + group] += dt;
    }
  }
  stamp = now;
}
}

extern "C" RPscope rp_enter(unsigned next, const void *obj)
{
  RPscope saved = {};
  if (dmaProbeMode != 9 || !cur || (!op && next != 70)) return saved;
  // Pipeline markers 170..179 use slots 70..79 and counts 90..99.
  const bool pipeline = next >= 170 && next <= 179;
  if (pipeline) {
    next -= 100;
    ++bins[next - 70 + 20];
  }
  if (obj) {
    for (auto &w : stats) {
      if (!w.key) break;
      if (w.key != obj) continue;
      charge();
      saved = {op, owner, 1};
      owner = &w;
      ++w.draws;
      return saved;
    }
    return saved;
  }
  // The blend called from a glyph belongs to both the font and alpha views.
  if (!pipeline && op == 72 && next >= 77 && next <= 79) next = 76;
  charge();
  saved = {op, owner, 1};
  op = next;
  if (op >= 90) {
    bins[op - 70 + 5]++;
    if (owner && op != 94) ++owner->objects;
  }
  return saved;
}

extern "C" void rp_leave(RPscope *saved)
{
  if (!saved->active) return;
  charge();
  owner = static_cast<WidgetStat *>(saved->owner);
  op = saved->op;
}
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
 int phase = MIXER_SCHEDULER_TIMER->CNT;
 int irq = probeIrqPhase;
 int wake = phase - irq;
 if(lastmix){unsigned d=t-lastmix;mc++;
 int a = irq - prevIrq, b = wake - prevWake;
 if (wake >= 0 && phase < 1000) {
   irqPhase.add(irq,a);
   wakePhase.add(wake,b);
 }
 unsigned err = d > 1000 ? d-1000 : 1000-d;
 totalError += err;
 if (err > 10) {
   int sign = d > 1000 ? 1 : -1;
   if (a*sign > 5 && a*sign > b*sign) ++lateIrq;
   else if (b*sign > 5) ++lateWake;
   else ++lateOther;
 }
#ifdef ETX_WIDGET_TEXT_PROBE
 intervalSum+=d;
#endif
 if(d>maxgap)maxgap=d;if(d<mingap)mingap=d;
 unsigned k=d<900?0:d<950?1:d<990?2:d<=1010?3:d<=1050?4:d<=1100?5:d<=1250?6:d<=1500?7:d<=2000?8:9;
 gaps[k]++;}
 prevIrq=irq; prevWake=wake; lastmix=t;if(DMA2D->CR & DMA2D_CR_START)busy++;
}
extern "C" void rp_submit(){if(cur){submitted=rp_time();rp_count(29,1);}}
extern "C" void rp_irq(){if(submitted && state.load()==2){
 unsigned d=rp_time()-submitted;submitted=0;irqn++;irqsum+=d;if(d>irqmax)irqmax=d;}}
static const uint16_t *previousFrame;
static std::atomic<const uint16_t *> displayed{nullptr};
extern "C" void rp_compare(const uint16_t *buffer){
 displayed.store(buffer);
 if(!cur || requestedOverdraw!=4)return;
 if(previousFrame && previousFrame!=buffer){
   unsigned different=0;
   for(unsigned i=0;i<LCD_W*LCD_H;++i)different+=buffer[i]!=previousFrame[i];
   cur->v[66]=LCD_W*LCD_H;
   cur->v[67]=different;
 }
 previousFrame=buffer;
}
#ifdef ETX_ELRS_PROBE
#include "elrs_probe.inc"
#endif
extern "C" void rp_startloop(){
#ifdef ETX_ELRS_PROBE
 elrsTest::tick();
#endif
 if(state.load()==1){
  irqPhase={}; wakePhase={}; lateIrq=lateWake=lateOther=totalError=0;
  mc=maxgap=lastmix=busy=irqsum=irqmax=irqn=submitted=0;mingap=0xffffffff;
  for(auto &g:gaps)g=0;
  memset(stats,0,sizeof(stats));
  // Switch at a frame boundary on the UI task, never mid-transfer from CLI.
  memset(dmaStats,0,sizeof(dmaStats));
  dmaProbeMode=requestedDmaMode;
#ifdef ETX_WIDGET_TEXT_PROBE
  intervalSum=0;
  widgetText::start(requestedCache);
#endif
  stockRenderer=requestedStock;
  if (dmaProbeMode != 7) panelResetDamage();
  overdraw=requestedOverdraw;previousFrame=nullptr;
  n=0;started=portGET_RUN_TIME_COUNTER_VALUE();state.store(2);
 }
 if(state.load()!=2)return;
 if(requestedOverdraw==4)overdraw=(n&1)?3:0;
 memset(bins,0,sizeof(bins));
 cur=&samples[n];memset(cur,0,sizeof(*cur));
 beginTime=rp_time();beginCpu=rp_task();cur->v[0]=portGET_RUN_TIME_COUNTER_VALUE()-started;
}
extern "C" void rp_endloop(){
 if(!cur)return;
 cur->v[1]=rp_time()-beginTime;cur->v[2]=rp_task()-beginCpu;
 memcpy(cur->v+70,bins,sizeof(bins));
 cur=nullptr;
 if(++n==N || portGET_RUN_TIME_COUNTER_VALUE()-started>=8000000){
#ifdef ETX_ELRS_PROBE
 if(mode==8 && (rpRowPage || dmaProbeMode==1 || dmaProbeMode==3)){
   auto p=displayed.load();
   if(p){memcpy(elrsTest::frame,p,sizeof(elrsTest::frame));elrsTest::frozen=true;}
 }
#endif
 rp_screen(mode,n,1);rpRowPage=0;if (dmaProbeMode == 8) panelResetDamage();stockRenderer=false;dmaProbeMode=0;overdraw=3;
#ifdef ETX_WIDGET_TEXT_PROBE
 benchUntil.store(0);
 widgetText::report(dmaStats);
 widgetText::start(1);
#endif
 state.store(3);}
}
extern "C" void rp_invalidate(){
 if(!cur)return;
 rp_screen(mode,n,0);if(mode==1||mode==4||mode==6||mode==8)lv_obj_invalidate(lv_scr_act());
 if(mode==2){lv_area_t a={0,LCD_H/2-40,LCD_W-1,LCD_H/2-1};
#ifdef ETX_LV96
   lv_inv_area(lv_display_get_default(), &a);
#else
   _lv_inv_area(lv_disp_get_default(), &a);
#endif
 }
}
// Read the most recently submitted RGB565 scanline outside timed runs.
static int probeRow(const char *arg)
{
  auto frame = displayed.load();
#ifdef ETX_ELRS_PROBE
  if(elrsTest::frozen) frame=elrsTest::frame;
#endif
  if (!frame || !arg || !*arg) return 0;
  char *end;
  unsigned long y = strtoul(arg, &end, 10);
  if (*end || y >= LCD_H) return 0;
  const auto row = frame + y * LCD_W;
  unsigned runs = 0;
  for (unsigned x = 0; x < LCD_W;) {
    unsigned start = x;
    uint16_t color = row[x++];
    while (x < LCD_W && row[x] == color) ++x;
    cliSerialPrintf("%04x%04x", x - start, unsigned(color));
    if (++runs % 32 == 0) vTaskDelay(2);
  }
  cliSerialCrlf();
  return 0;
}

static int cliProbe(const char **argv){
 if(state.load()==1||state.load()==2){cliSerialPrint("Busy");return 0;}
#ifdef ETX_WIDGET_TEXT_PROBE
#ifdef ETX_ELRS_PROBE
 if(argv[1] && !strncmp(argv[1],"elrs",4))return elrsTest::cli(argv[1]);
#endif
 if (argv[1] && !strcmp(argv[1],"period")) {
   reportSync();
   cliSerialPrint("Mixer period %u us", unsigned(getMixerSchedulerPeriod()));
   return 0;
 }
#endif
 if (argv[1] && !strcmp(argv[1],"version")) {
   cliSerialPrint("render " GIT_STR " LVGL %u.%u.%u", LVGL_VERSION_MAJOR,
                  LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
   return 0;
 }
 if (argv[1] && !strcmp(argv[1],"row")) return probeRow(argv[2]);
 if(!argv[1]||argv[1][0]<'0' ||argv[1][0]>'8'){cliSerialPrint("probe 0 idle 1 full 2 band 3 light 4 lightfull 5-6 menu 7-8 channels. Suffix q stock, y stock timed, x timed, u staged without tile reuse, b original copy, k verify panel, s SW, v verify, c copy, f fill");return 0;}
 if(state.load()==3 && argv[1][1]=='r')goto dump;
 requestedOverdraw=argv[1][1]=='p'?4:argv[1][1]=='s'?0:argv[1][1]=='w'?1:argv[1][1]=='t'?2:3;
#ifdef ETX_WIDGET_TEXT_PROBE
 requestedCache=argv[1][1]=='n'?0:argv[1][1]=='j'?2:argv[1][1]=='l'?3:1;
#endif
 requestedStock=argv[1][1]=='q' || argv[1][1]=='y';
 switch (argv[1][1]) {
   case 'y': case 'x': requestedDmaMode=9; break;
   case 'b': requestedDmaMode=6; break;
   case 'k': requestedDmaMode=7; break;
   case 'u': requestedDmaMode=8; break;
   case 's': requestedDmaMode=1; break; // software
   case 'v': requestedDmaMode=3; break; // check each DMA output
   case 'f': requestedDmaMode=4; break; // fills alone
   case 'c': requestedDmaMode=5; break; // copies alone
   default: requestedDmaMode=2;
 }
#ifdef ETX_WIDGET_TEXT_PROBE
 // Explicit one-shot bench run. Keep module feedback intact, time out even
 // if the UI task stalls, and exclude the timer transition from sampling.
 if (argv[1][1] && !strcmp(argv[1]+2,"1k")) {
   if (!isModuleCrossfire(INTERNAL_MODULE) || INT_CROSSFIRE_BAUDRATE < 400000 ||
       mixerSchedulerGetPeriod(EXTERNAL_MODULE)) {
     reportSync();
     return -1;
   }
   benchUntil.store(timersGetMsTick()+11000);
   vTaskDelay(pdMS_TO_TICKS(150));
   cliSerialPrint("Bench period %u us",unsigned(getMixerSchedulerPeriod()));
 }
#endif
 rpRowPage=argv[1][0]=='8' && argv[1][1] && strchr("mMoO",argv[1][1]) ? argv[1][1] : 0;
 mode=argv[1][0]-'0'; state.store(1);
 for(int i=0;i<1300 && state.load()!=3;i++)vTaskDelay(pdMS_TO_TICKS(10));
 if(state.load()!=3){cliSerialPrint("Probe timeout");return 0;}
dump:
#ifdef ETX_WIDGET_TEXT_PROBE
 cliSerialPrint("INTERVAL_SUM %lu", (unsigned long)intervalSum);
#endif
 cliSerialPrint("PHASE %lu %lu %lu %lu %lu %lu %lu %lu",irqPhase.sum,irqPhase.peak,irqPhase.large,irqPhase.moved,wakePhase.sum,wakePhase.peak,wakePhase.large,wakePhase.moved);
 cliSerialPrint("ERR %u %u %u %u",lateIrq,lateWake,lateOther,totalError);
 cliSerialPrint("RP %u %u %lu %lu %lu %lu %lu",mode,n,(unsigned long)SystemCoreClock,(unsigned long)mc,(unsigned long)mingap,(unsigned long)maxgap,(unsigned long)busy);
 cliSerialPrint("DMA %lu %lu %lu %lu %lu %lu",dmaStats[0],dmaStats[1],dmaStats[2],dmaStats[3],dmaStats[4],dmaStats[5]);
 cliSerialPrint("IRQ %lu %lu %lu",(unsigned long)irqn,(unsigned long)irqsum,(unsigned long)irqmax);
 for(int j=0;j<10;j++)cliSerialPrint("G %d %lu",j,(unsigned long)gaps[j]);
 for(auto &w:stats)if(w.key){
  vTaskDelay(5);
  cliSerialPrint("W %u %u %u %u %s",w.zone,w.calls,w.total,w.peak,w.name);
  if(requestedDmaMode == 9) {
    vTaskDelay(5);
    cliSerialPrint("P %u %u %u %u %u %u %u %s",w.zone,w.draws,w.paint[0],w.paint[1],w.paint[2],w.paint[3],w.paint[4],w.name);
    vTaskDelay(5);
    cliSerialPrint("E %u %u %u %u %u %u %u %s",w.zone,w.objects,w.events[0],w.events[1],w.events[2],w.events[3],w.events[4],w.name);
  }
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
