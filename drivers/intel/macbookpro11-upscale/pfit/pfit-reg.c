// Command OS test tool (R-0659): read or change the Haswell panel fitter filter at runtime.
// Root only. Touches PF_CTL bits 24:23 of the fitter that is on, then rewrites PF_WIN_SZ to arm it.
// usage: pfit-reg show | pfit-reg filter 0..3   (0 programmed, 1 medium 3x3 = i915 default, 2 edge enhance, 3 edge soften)
// i915 writes the default back on the next mode change.
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
static volatile uint32_t *mm;
static uint32_t rd(uint32_t o){return mm[o/4];}
static void wr(uint32_t o,uint32_t v){mm[o/4]=v;}
int main(int c,char**v){
  int fd=open("/sys/bus/pci/devices/0000:00:02.0/resource0",O_RDWR|O_SYNC);
  if(fd<0){perror("resource0");return 2;}
  mm=mmap(0,2u<<20,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
  if(mm==MAP_FAILED){perror("mmap");return 2;}
  const uint32_t base[3]={0x68000,0x68800,0x69000};
  int on=-1;
  for(int p=0;p<3;p++){uint32_t ctl=rd(base[p]+0x80),sz=rd(base[p]+0x74),pos=rd(base[p]+0x70);
    printf("pf%c ctl=%08x enable=%u pipe=%u filter=%u win=%ux%u at %u,%u\n","ABC"[p],ctl,ctl>>31,(ctl>>29)&3,(ctl>>23)&3,sz>>16,sz&0xffff,pos>>16,pos&0xffff);
    if((ctl>>31)&&on<0)on=p;}
  if(c>=3&&!strcmp(v[1],"filter")){int f=atoi(v[2]);if(f<0||f>3||on<0){fprintf(stderr,"no fitter on or bad filter\n");return 3;}
    uint32_t b=base[on],ctl=rd(b+0x80);wr(b+0x80,(ctl&~(3u<<23))|((uint32_t)f<<23));wr(b+0x74,rd(b+0x74));
    usleep(50000);printf("set pf%c filter=%u now ctl=%08x\n","ABC"[on],f,rd(b+0x80));}
  return 0;}
