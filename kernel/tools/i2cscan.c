/* i2cscan BUS [ADDR REG]: list the addresses that answer on /dev/i2c-BUS, or read one register */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
/* i2cscan BUS [ADDR REG]: list devices that ACK a 1-byte read, or read one register */
static int rd(int fd,int a,int r){struct i2c_smbus_ioctl_data d;union i2c_smbus_data v;
 if(ioctl(fd,I2C_SLAVE_FORCE,a)<0)return -1;
 if(r<0){d.read_write=I2C_SMBUS_READ;d.command=0;d.size=I2C_SMBUS_BYTE;d.data=&v;}
 else{d.read_write=I2C_SMBUS_READ;d.command=r;d.size=I2C_SMBUS_BYTE_DATA;d.data=&v;}
 if(ioctl(fd,I2C_SMBUS,&d)<0)return -1;return v.byte;}
int main(int c,char**v){char p[32];snprintf(p,32,"/dev/i2c-%s",v[1]);int fd=open(p,O_RDWR);if(fd<0){perror(p);return 1;}
 if(c>3){int x=rd(fd,strtol(v[2],0,0),strtol(v[3],0,0));printf("%s 0x%02x reg 0x%02x = %d (0x%02x)\n",p,(int)strtol(v[2],0,0),(int)strtol(v[3],0,0),x,x&0xff);return 0;}
 printf("%s:",p);for(int a=0x08;a<0x78;a++)if(rd(fd,a,-1)>=0)printf(" 0x%02x",a);printf("\n");return 0;}
