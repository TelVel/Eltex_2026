obj-m += ip_blacklist.o

all:
	make -C /lib/modules/$(shell uname -r)/build M=$(PWD) modules
insert:
	sudo insmod ip_blacklist.ko
remove:
	sudo rmmod ip_blacklist.ko
show:
	dmesg | tail -10
see_info:
	modinfo -a ip_blacklist.ko
	modinfo -d ip_blacklist.ko
clean:
	make -C /lib/modules/$(shell uname -r)/build M=$(PWD) clean