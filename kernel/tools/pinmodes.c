/* pinmodes: every GPIO's pin-mux mode (the MT8167 GPIO block's MODE registers) through /dev/mem */
#include <stdio.h>
#include <fcntl.h>
#include <sys/mman.h>
int main(void){int fd=open("/dev/mem",O_RDONLY|O_SYNC);if(fd<0){perror("mem");return 1;}
volatile unsigned*b=mmap(0,0x1000,PROT_READ,MAP_SHARED,fd,0x10005000);if(b==MAP_FAILED){perror("mmap");return 1;}
for(int p=0;p<125;p++){unsigned r=b[(0x300+(p/5)*0x10)/4];unsigned m=(r>>((p%5)*3))&7;printf("%d:%u%s",p,m,(p%10==9)?"\n":" ");}printf("\n");return 0;}
