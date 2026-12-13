#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
/* afereg OFF... : print AFE registers (0x11140000 + OFF); afereg -w N OFF...: N samples 20 ms apart */
int main(int c,char**v){int fd=open("/dev/mem",O_RDONLY|O_SYNC);if(fd<0){perror("mem");return 1;}
volatile unsigned*b=mmap(0,0x1000,PROT_READ,MAP_SHARED,fd,0x11140000);if(b==MAP_FAILED){perror("mmap");return 1;}
int n=1,i0=1;if(c>2&&v[1][0]=='-'){n=atoi(v[2]);i0=3;}
for(int k=0;k<n;k++){for(int i=i0;i<c;i++){unsigned o=strtoul(v[i],0,0);printf("%03x=%08x ",o,b[o/4]);}printf("\n");if(n>1)usleep(20000);}return 0;}
