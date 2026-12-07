
XECHO		?=echo 
CC		?=gcc
CFLAGS 		?= -lpthread -std=gnu99 -Wall -O2

OBJS := $(patsubst %.o, %.o, $(foreach OBJTREE,${LISTDIR},$(wildcard ${OBJTREE}/*.o)))

vpath %.o $(LISTDIR)	#声明%.o都在$(LISTDIR)目录里查找
vpath %.c $(SOURCE)		#声明%.c都在$(SOURCE)目录里查找
vpath %.S $(SOURCE)		#声明%.S都在$(SOURCE)目录里查找

$(OUTPUTNAME): $(OBJS)
	$(CC) -o $(OUTPUTDIR)/$@ $(OBJS) $(CFLAGS)
	@$(XECHO) "--------------------------------finish--------------------------------"
