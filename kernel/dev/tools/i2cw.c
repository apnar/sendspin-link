/* i2cw BUS ADDR REG VALUE: write one byte register over /dev/i2c-BUS */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
/* i2cw BUS ADDR REG VAL: write one byte register (forced: the device has a driver) */
int main(int c,char**v){if(c<5)return 2;char p[32];snprintf(p,32,"/dev/i2c-%s",v[1]);int fd=open(p,O_RDWR);if(fd<0){perror(p);return 1;}
if(ioctl(fd,I2C_SLAVE_FORCE,(int)strtol(v[2],0,0))<0){perror("slave");return 1;}
union i2c_smbus_data d;d.byte=strtol(v[4],0,0);struct i2c_smbus_ioctl_data a={I2C_SMBUS_WRITE,(unsigned char)strtol(v[3],0,0),I2C_SMBUS_BYTE_DATA,&d};
if(ioctl(fd,I2C_SMBUS,&a)<0){perror("write");return 1;}printf("wrote 0x%02x to 0x%02x\n",d.byte,(int)strtol(v[3],0,0));return 0;}
