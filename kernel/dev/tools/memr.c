/* memr ADDR...: read 32-bit MMIO registers through /dev/mem */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <fcntl.h>
#include <sys/mman.h>
int main(int c, char **v)
{
	int fd = open("/dev/mem", O_RDONLY | O_SYNC);
	if (fd < 0) { perror("/dev/mem"); return 1; }
	for (int i = 1; i < c; i++) {
		unsigned long a = strtoul(v[i], 0, 0), pg = a & ~0xfffUL;
		volatile uint32_t *p = mmap(0, 4096, PROT_READ, MAP_SHARED, fd, pg);
		if (p == MAP_FAILED) { perror("mmap"); return 1; }
		printf("%08lx=%08x\n", a, p[(a - pg) / 4]);
		munmap((void *)p, 4096);
	}
	return 0;
}
