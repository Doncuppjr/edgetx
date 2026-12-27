#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void rp_count(unsigned id,unsigned value);
uint32_t rp_time(void);
uint32_t rp_task(void);
int rp_overdraw(unsigned bit);
void rp_startloop(void);
void rp_endloop(void);
void rp_invalidate(void);
void rp_screen(unsigned mode,unsigned frame,int close);
void rp_widget(const void*,const char*,unsigned,unsigned);
void rp_compare(const uint16_t *buffer);
void rp_submit(void);
void rp_irq(void);
void rp_mix(uint32_t t);
int rp_detail(void);
typedef struct {unsigned op; void *owner; unsigned active;} RPscope;
RPscope rp_enter(unsigned op, const void *obj);
void rp_leave(RPscope *scope);
#define RP_SCOPE(i,obj) RPscope rp_scope __attribute__((cleanup(rp_leave))) = rp_enter(i,obj)
#ifdef __cplusplus
}
#endif
typedef struct {unsigned id;uint32_t start;} RPspan;
static inline void rp_done(RPspan *s){if(s->start) {rp_count(s->id,rp_time()-s->start);rp_count(s->id+1,1);}}
#define RP_OP(i) RPspan rps __attribute__((cleanup(rp_done)))={i,rp_detail()?rp_time():0}
#define RP_BLOCK(i,code) do{uint32_t rpa=rp_time(),rpb=rp_task();code;rp_count(i,rp_time()-rpa);rp_count(i+1,rp_task()-rpb);}while(0)
