/* memw ADDR MASK VALUE: read-modify-write one 32-bit MMIO register through /dev/mem */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <sys/mman.h>
/* memw ADDR MASK VAL: read-modify-write a 32-bit MMIO register */
int main(int c,char**v){if(c<4)return 2;int fd=open("/dev/mem",O_RDWR|O_SYNC);if(fd<0){perror("mem");return 1;}
unsigned long a=strtoul(v[1],0,0),pg=a&~0xfffUL;volatile unsigned*b=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,pg);if(b==MAP_FAILED){perror("mmap");return 1;}
unsigned m=strtoul(v[2],0,0),x=strtoul(v[3],0,0),o=b[(a-pg)/4];b[(a-pg)/4]=(o&~m)|(x&m);printf("%#lx: %08x -> %08x\n",a,o,b[(a-pg)/4]);return 0;}
