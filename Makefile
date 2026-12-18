LABS := 01_chrdevbase 02_newchrled 03_gpioled 04_keyirq 05_ap3216c
.PHONY: all clean test
all clean:
	@set -e; for d in $(LABS); do $(MAKE) -C $$d $@; done
test:
	python3 -B -m unittest discover -s tools -v
