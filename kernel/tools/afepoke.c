/* afepoke OFF MASK VALUE: read-modify-write one AFE register (0x11140000 + OFF) through /dev/mem */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <sys/mman.h>
/* afepoke OFF MASK VAL: read-modify-write an AFE register (0x11140000 + OFF), print before/after */
int main(int c,char**v){if(c<4)return 2;int fd=open("/dev/mem",O_RDWR|O_SYNC);if(fd<0){perror("mem");return 1;}
volatile unsigned*b=mmap(0,0x1000,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0x11140000);if(b==MAP_FAILED){perror("mmap");return 1;}
unsigned o=strtoul(v[1],0,0),m=strtoul(v[2],0,0),x=strtoul(v[3],0,0);unsigned a=b[o/4];b[o/4]=(a&~m)|(x&m);printf("%03x: %08x -> %08x\n",o,a,b[o/4]);return 0;}
