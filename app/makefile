
XECHO		?=echo 
CC		?=gcc
CFLAGS 		?= -lpthread -std=gnu99 -Wall -O2


#包含源文件的目录
SOURCE		= ./ ./test

# app/test/ 里还有原 STM32 版留下的文件（依赖 GPIO 等板级定义），
# 这里不参与编译；Windows 版用的是 Makefile.mingw，同样不列它们。
LEGACY_SRC	= ./test/bdd_init.c ./test/test_bdd.c ./test/test_irq.c \
		  ./test/wsn_fatfs_test.c ./test/wsn_sd_test.c





#函数foreach把OBJDIRS中的单词逐个放在OBJTREE临时变量里，然后执行第三个参数(表达式)，
#一直到OBJDIRS中的单词被取完，把表达式多次返回的结果都返回。
APP_SRCS := $(filter-out ${LEGACY_SRC}, $(foreach OBJTREE,${SOURCE},$(wildcard ${OBJTREE}/*.c)))

OBJS := $(notdir $(patsubst %.c, %.o, ${APP_SRCS}))
OBJS += $(notdir $(patsubst %.S, %.o, $(foreach OBJTREE,${SOURCE},$(wildcard ${OBJTREE}/*.S))))



vpath %.o $(LISTDIR)	#声明%.o都在$(LISTDIR)目录里查找
vpath %.c $(SOURCE)		#声明%.c都在$(SOURCE)目录里查找
vpath %.S $(SOURCE)		#声明%.S都在$(SOURCE)目录里查找



all:$(OBJS)
	@$(XECHO) "-------------------all the .o list into ${LISTDIR} folder-----------------"


%.o:%.c
	$(CC) $(INCLUDES) $(CFLAGS) -c -o $(LISTDIR)/$@ $<

%.o:%.S
	$(CC) $(INCLUDES) $(CFLAGS) -c -o $(LISTDIR)/$@ $<

