/* swstate DEV...: print each input device's name, its SW_LINEIN_INSERT and SW_HEADPHONE_INSERT states (EVIOCGSW) */
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
int main(int c,char**v){for(int i=1;i<c;i++){int fd=open(v[i],O_RDONLY);if(fd<0){perror(v[i]);continue;}
 char n[64]={0};unsigned long sw[2]={0};ioctl(fd,EVIOCGNAME(sizeof n),n);ioctl(fd,EVIOCGSW(sizeof sw),sw);
 printf("%s %s linein=%d headphone=%d\n",v[i],n,(int)((sw[0]>>SW_LINEIN_INSERT)&1),(int)((sw[0]>>SW_HEADPHONE_INSERT)&1));close(fd);}return 0;}
