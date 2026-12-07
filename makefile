CROSS_COMPILE	?=
XECHO			?=echo
# `dirs` 是文件里的第一个目标，这里显式指定默认目标，保证裸 `make` 真的会构建。
.DEFAULT_GOAL := all
# 本树里 LVGL 的显示后端是原生 Win32，所以 Linux 构建里图形 demo 永远关闭。
# Windows 上请改用 `make -f Makefile.mingw LVGL=1`（见 docs/LVGL_PORT.md）。
# JavaScript 引擎同样暂时只接进了 Makefile.mingw（见 docs/JS_PORT.md）。
CFLAGS 			?= -lpthread -std=gnu99 -DCONFIG_LVGL=0 -DCONFIG_JS=0 -DCONFIG_FS=1 #-Wall -O2
MAKE			?=make

TOPDIR			= $(PWD)
LISTDIR			= $(TOPDIR)/output/list
OUTPUTDIR		= $(TOPDIR)/output
OUTPUTNAME		= wsnOS

export OUTPUTNAME OUTPUTDIR LISTDIR


AR	= $(CROSS_COMPILE)ar
AS	= $(CROSS_COMPILE)as
CC	= $(CROSS_COMPILE)gcc
LD	= $(CROSS_COMPILE)ld

export XECHO CFLAGS MAKE AR AS CC LD

INCDIR		= $(TOPDIR)/kernel/inc \
		  $(TOPDIR)/port \
		  $(TOPDIR)/port/fs \
		  $(TOPDIR)/port/bsp_linux \
		  $(TOPDIR)/bdd \
		  $(TOPDIR)/sys_framework \
		  $(TOPDIR)/app

INCLUDES	= $(foreach INCTREE,${INCDIR},$(addprefix -I, ${INCTREE}) )
export INCLUDES


OBJSDIR	= $(LISTDIR)

MAKEFILEDIR = $(TOPDIR)/kernel \
	      $(TOPDIR)/port \
	      $(TOPDIR)/bdd \
	      $(TOPDIR)/app 

	

# 全新检出时先把目录建好（顶层 makefile 不再要求手工 mkdir）。
dirs:
	@mkdir -p $(OUTPUTDIR) $(LISTDIR)

all: dirs
	@for dir in $(MAKEFILEDIR) ; do\
		if [ -f makefile ]; then \
			$(MAKE) -C $$dir || exit "$$?";\
		fi;\
		done	
	$(MAKE) -C $(OUTPUTDIR)

# output/list/ 与 Windows 构建（Makefile.mingw）共用，那边会把源码树镜像成子目录，
# 所以这里用 -f -r。
clean:
	rm -rf $(LISTDIR)/* $(OUTPUTDIR)/$(OUTPUTNAME)

.PHONY: all dirs clean
