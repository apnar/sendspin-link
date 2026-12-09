// SPDX-License-Identifier: GPL-2.0
/* regpeek: read (and with write=1 set) one 32-bit physical register, print it, and refuse to stay loaded.
 * For the Echo Link's BROM download flag (0x10209050) and such: this kernel has no /dev/mem.
 *   insmod regpeek.ko addr=0x10209050 [write=1 val=0x...]   -> "regpeek: 0x10209050: <before> -> <after>" in dmesg */
#include <linux/module.h>
#include <linux/io.h>

static unsigned long addr = 0x10209050;
module_param(addr, ulong, 0);
static unsigned int val;
module_param(val, uint, 0);
static int write;
module_param(write, int, 0);

static int __init regpeek_init(void)
{
	void __iomem *page = ioremap(addr & ~0xfffUL, 0x1000);
	void __iomem *reg;
	u32 before, after;

	if (!page)
		return -ENOMEM;
	reg = page + (addr & 0xfff);
	before = readl(reg);
	if (write)
		writel(val, reg);
	after = readl(reg);
	pr_info("regpeek: %#lx: %#x -> %#x\n", addr, before, after);
	iounmap(page);
	return -EAGAIN;		/* done: nothing stays loaded */
}

/* No exit function on purpose: built against a 4.4.22 tree whose struct module matches Amazon's in size and up to
 * init (0x158) but not at exit (0x2a0 here, 0x2d8 in Amazon's modules); init refuses to stay loaded, so exit is never
 * needed, and everything past init stays zero for the kernel to fill in. */
module_init(regpeek_init);
MODULE_LICENSE("GPL");
