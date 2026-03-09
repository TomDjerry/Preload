OBJECT_FILES_NON_STANDARD_preload_transient_module.o := y
obj-m += preload_transient_module.o 

all:
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(shell pwd) modules

clean:
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(shell pwd) clean