/* LE width/alias oracle: GCC -fsanitize=thread hooks, no libtsan. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <signal.h>
#include <unistd.h>
extern unsigned char *g_mk4Arena; extern unsigned int g_mk4ArenaSize;
#define STATIC_END 0x124000u
static uint8_t *sr;      /* per byte: bitmask of widths read at this start offset while unwritten */
static uint8_t *wmark;   /* per byte: (log2size+1)|(idx<<4); 0=never, 0xFF=neutral(memset), 0xFE=file */
static uint32_t *wsite;  /* per byte: write site index */
static uint32_t *origin; /* per byte: static offset+1 this byte was memcpy'd from */
#define NS (1<<18)
static uint64_t site[NS]; static uint32_t nsites=1;
static uint32_t site_ix(uint64_t pc){uint32_t h=(uint32_t)((pc*0x9E3779B97F4A7C15ull)>>46);
  for(;;){ if(site[h]==pc) return h; if(!site[h]){site[h]=pc;nsites++;return h;} h=(h+1)&(NS-1);} }
typedef struct {uint64_t rpc; uint32_t ws; uint32_t va; uint64_t n; uint8_t rsz,wsz,idx,used;} A;
#define NA (1<<20)
static A *al;
static void alias(uint64_t rpc,uint32_t ws,uint8_t rsz,uint8_t wsz,uint8_t idx,uint32_t off){
  uint64_t k=rpc^((uint64_t)ws<<20)^(rsz*131)^(wsz*1031)^(idx*65537ull);
  uint32_t h=(uint32_t)((k*0x9E3779B97F4A7C15ull)>>44);
  for(;;){A*a=&al[h]; if(!a->used){a->used=1;a->rpc=rpc;a->ws=ws;a->rsz=rsz;a->wsz=wsz;a->idx=idx;a->va=off+0x400000;a->n=1;return;}
    if(a->rpc==rpc&&a->ws==ws&&a->rsz==rsz&&a->wsz==wsz&&a->idx==idx){a->n++;return;} h=(h+1)&(NA-1);} }
static int ready;
static void init(void){ size_t n=g_mk4ArenaSize; sr=calloc(STATIC_END,1); wmark=calloc(n,1); wsite=calloc(n,4); origin=calloc(n,4); al=calloc(NA,sizeof(A)); ready=1; }
static inline int inar(const void*p,unsigned n,uint32_t*o){ if(!g_mk4Arena||!g_mk4ArenaSize) return 0; uint64_t d=(uint64_t)p-(uint64_t)g_mk4Arena; if(d>=g_mk4ArenaSize||d+n>g_mk4ArenaSize) return 0; if(!ready) init(); *o=(uint32_t)d; return 1; }
static inline int lg(unsigned s){return s==1?0:s==2?1:s==4?2:s==8?3:s==16?4:5;}
static void rd(const void*p,unsigned s,uint64_t pc){ uint32_t o; if(!inar(p,s,&o))return;
  uint8_t m=wmark[o];
  uint32_t org = origin[o];
  if(org && org-1<STATIC_END){ sr[org-1]|=1<<lg(s); return; }
  if(m==0){ if(o<STATIC_END) sr[o]|=1<<lg(s); return; }
  if(m>=0xFE) return;
  /* same-size same-start: fine. */
  unsigned wl=(m&15)-1; unsigned wsz=1u<<wl; unsigned idx=m>>4;
  if(wsz==s&&idx==0){ int same=1; for(unsigned i=1;i<s;i++) if(wmark[o+i]!=(uint8_t)((i<<4)|(wl+1))){same=0;break;} if(same) return; }
  alias(pc,wsite[o],s,wsz,idx,o);
}
static uint32_t watch; static int wn;
static void wr(void*p,unsigned s,uint64_t pc){ uint32_t o; if(!inar(p,s,&o))return; uint32_t st=site_ix(pc); int l=lg(s);
  if(!watch){const char*w=getenv("WT_WATCH"); watch=w?strtoul(w,0,16)-0x400000:1;}
  if(o<=watch&&watch<o+s&&wn<4000){wn++;unsigned long v=0;memcpy(&v,p,s);fprintf(stderr,"WATCHW pc=%lx sz=%u val=%lx\n",pc,s,v);}
  for(unsigned i=0;i<s;i++){ wmark[o+i]=(uint8_t)((i<<4)|(l+1)); wsite[o+i]=st; origin[o+i]=0; } }
#define H(n) void __tsan_read##n(void*p){rd(p,n,(uint64_t)__builtin_return_address(0));} void __tsan_write##n(void*p){wr(p,n,(uint64_t)__builtin_return_address(0));} \
 void __tsan_unaligned_read##n(void*p){rd(p,n,(uint64_t)__builtin_return_address(0));} void __tsan_unaligned_write##n(void*p){wr(p,n,(uint64_t)__builtin_return_address(0));} \
 void __tsan_volatile_read##n(void*p){rd(p,n,(uint64_t)__builtin_return_address(0));} void __tsan_volatile_write##n(void*p){wr(p,n,(uint64_t)__builtin_return_address(0));}
H(1) H(2) H(4) H(8) H(16)
void __tsan_init(void){} void __tsan_func_entry(void*a){} void __tsan_func_exit(void){}
void __tsan_vptr_read(void*a){} void __tsan_vptr_update(void*a,void*b){}
void __tsan_read_range(void*p,unsigned long n){} void __tsan_write_range(void*p,unsigned long n){uint32_t o; if(inar(p,n,&o)) memset(wmark+o,0xFF,n);}
void *__real_memcpy(void*,const void*,size_t); void *__real_memmove(void*,const void*,size_t); void *__real_memset(void*,int,size_t);
size_t __real_fread(void*,size_t,size_t,FILE*);
static void cp(void*d,const void*s,size_t n){ uint32_t od,os; if(!n||!inar(d,n,&od))return;
  if(inar(s,n,&os)){ for(size_t i=0;i<n;i++){ uint8_t m=wmark[os+i]; uint32_t g=origin[os+i]; if(m==0&&os+i<STATIC_END) g=os+i+1; wmark[od+i]=m?m:0xFF; wsite[od+i]=wsite[os+i]; origin[od+i]=g; } }
  else { __real_memset(wmark+od,0xFE,n); __real_memset(origin+od,0,n*4);} }
void *__wrap_memcpy(void*d,const void*s,size_t n){uint32_t od; if(watch>1&&inar(d,n,&od)&&od<=watch&&watch<od+n) fprintf(stderr,"WATCHW memcpy from %p n=%zu pc=%lx\n",s,n,(uint64_t)__builtin_return_address(0)); cp(d,s,n);return __real_memcpy(d,s,n);}
void *__wrap_memmove(void*d,const void*s,size_t n){cp(d,s,n);return __real_memmove(d,s,n);}
void *__wrap_memset(void*d,int c,size_t n){uint32_t o; if(n&&inar(d,n,&o)){__real_memset(wmark+o,0xFF,n);__real_memset(origin+o,0,n*4);} return __real_memset(d,c,n);}
size_t __wrap_fread(void*b,size_t a,size_t c,FILE*f){size_t r=__real_fread(b,a,c,f);uint32_t o; if(r&&inar(b,r*a,&o)){__real_memset(wmark+o,0xFE,r*a);__real_memset(origin+o,0,(r*a)*4);} return r;}
__attribute__((destructor)) static void dump(void){ { const char*ad=getenv("WT_ARENA"); if(ad&&g_mk4Arena){FILE*f=fopen(ad,"wb"); if(f){fwrite(g_mk4Arena,1,0xba1000,f);fclose(f);}} } if(!ready)return; const char*dir=getenv("WT_OUT"); char pth[512]; if(!dir)dir=".";
  snprintf(pth,sizeof pth,"%s/static.tsv",dir); FILE*f=fopen(pth,"w"); for(uint32_t i=0;i<STATIC_END;i++) if(sr[i]) fprintf(f,"%08x\t%u\n",i+0x400000,sr[i]); fclose(f);
  snprintf(pth,sizeof pth,"%s/alias.tsv",dir); f=fopen(pth,"w"); for(uint32_t i=0;i<NA;i++) if(al[i].used) fprintf(f,"%lx\t%lx\t%u\t%u\t%u\t%08x\t%lu\n",al[i].rpc,site[al[i].ws],al[i].rsz,al[i].wsz,al[i].idx,al[i].va,al[i].n); fclose(f);
  snprintf(pth,sizeof pth,"%s/written.tsv",dir); f=fopen(pth,"w"); for(uint32_t i=0;i<STATIC_END;i++) if(wmark[i]) fprintf(f,"%08x\n",i+0x400000); fclose(f);
}

static void onterm(int n){ exit(0);} __attribute__((constructor)) static void sig(void){ signal(SIGTERM,onterm);}
