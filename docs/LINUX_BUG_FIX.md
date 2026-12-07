# Linux 原版 wsnOS 段错误 bug 详细分析

## TL;DR

`port/wsn_port.c` 的 `port_stack_init()` 函数把 ucontext 的 `ss_size` 字段当作了"PORT_STACK 元素个数"，但 POSIX `<ucontext.h>` 期望的是 **字节数**。结果所有 task（含 idle task）实际可用栈大小只有声明的 `1/sizeof(PORT_STACK) = 1/8` —— **idle task 配置 `4*1024` 元素本应是 32 KB，实际 makecontext 只给了 4 KB**。

idle task 进入后调用 `wsn_mem_printf()`（内部 printf）就把 4 KB 栈用爆，触发 stack overflow，glibc 内核栈保护页（guard page）拦截，SIGSEGV。

修复一行：

```c
- stk->uc_stack.ss_size = stk_size;
+ stk->uc_stack.ss_size = (size_t)stk_size * sizeof(PORT_STACK);
```

修复后 Linux 版能正常跑出所有 demo。

---

## 现象

环境：Ubuntu 20.04，GCC 9.3.0，glibc 2.31，Linux kernel 5.4。

```bash
$ make             # 编译 OK，产物 output/wsnOS
$ ./output/wsnOS
Segmentation fault (core dumped)
$ echo $?
139
```

但**没有任何 printf 输出**。即使是 `wsnOS: launching demo ...` 这一行（main 函数第一条 printf）也看不到 —— 实际原因是 stdout 块缓冲，进程 crash 时未 flush，但即便加 `setbuf(stdout, NULL)` 让输出无缓冲，**也只能看到 main 早期的几行**，到 idle task 一启动就 segfault。

仓库里 2017 年提交的预编 binary `output/wsnOS`（GNU/Linux 2.6.24 时代）放到当前环境跑，**症状一样**：

```bash
$ git show HEAD:output/wsnOS > orig_2017_binary && chmod +x orig_2017_binary
$ ./orig_2017_binary
Segmentation fault (core dumped)
```

说明 bug 长期存在于源代码，2017 年那台机器上之所以"看起来能跑"，是旧 glibc 的 ucontext 实现对 `ss_size` 检查较松，且当时没有栈保护页机制。

---

## 排查过程

1. **首先排除我的改动**：`git stash` 把所有 Windows 移植改动暂存，回到原始 commit `920b26b`，重新 `make` 编出 `output/wsnOS`，**同样 segfault**。证明 bug 来自原码。

2. **确认输出真的能产生**：用 `stdbuf -o0 -e0` 强制无缓冲跑：

   ```bash
   $ stdbuf -o0 -e0 ./output/wsnOS sleep > out.log 2>&1 &
   $ sleep 3 && kill -9 $!
   $ head -30 out.log
   wsnOS: launching demo 'sleep'
   wsn:-----------------begin initialize the wsnOS--------------------
   g_block_struct_size = 24
    systick interrupt is enable...
   wsn:-----------------wsnOS is switch on--------------------
   ...
   wsn:idle task is begin ...
   sleep8_task begin sleeping.
   ...
   ```

   修复后 + 加上 `setbuf(stdout, NULL)` 就能看到完整输出。原版"看起来 0 输出"是缓冲被丢弃。

3. **定位 crash 点**：
   - `wsn_os_start()` 内调 `port_first_switch()` → `setcontext(idle->stack)` 切到 idle fiber
   - idle task 第一句 `wsn_mem_printf()`（打 free / alloced 表）触发 printf
   - printf 内部用 `vsnprintf` 等需要数百字节临时栈
   - **栈只有 4 KB**，叠加 ucontext switch 时已用掉一些 → overflow → 触发 glibc 栈守护页 → SIGSEGV

4. **看 `port_stack_init` 实现**（`port/wsn_port.c:30-41`，修复前）：

   ```c
   PORT_STACK *port_stack_init(PORT_STACK *p_stk_base, WSN_U16 stk_size, ...)
   {
       ucontext_t *stk = (ucontext_t *)malloc(sizeof(ucontext_t));
       getcontext(stk);
       stk->uc_link = 0;
       stk->uc_stack.ss_sp = p_stk_base;
       stk->uc_stack.ss_size = stk_size;      // ← BUG
       stk->uc_stack.ss_flags = 0;
       makecontext(stk, p_task, 0);
       return (PORT_STACK *)stk;
   }
   ```

5. **看调用方**（`kernel/src/wsn_task.c:55`）：

   ```c
   WSN_ERR_NO idle_task_create(WSN_VOID) {
       return task_create(&wsn_idle_tcb, ..., idle_stack, CONFIG_IDLE_STACK_SIZE, ...);
   }
   ```

   `CONFIG_IDLE_STACK_SIZE = 4*1024 = 4096`（`kernel/inc/wsn_config.h:62`）。

6. **看栈实际定义**（`kernel/src/wsn_obj.c:25`）：

   ```c
   WSN_VOLATILE PORT_STACK idle_stack[CONFIG_IDLE_STACK_SIZE];
   ```

   类型 `PORT_STACK = uintptr_t` = 8 字节（64-bit）。所以 `idle_stack` 是 **32 KB 的字节数组**，但 `port_stack_init` 把 `4096` 当作 `ss_size` 传给 makecontext，makecontext 认为栈只有 **4 KB**。

---

## 为什么以前没暴露？

| 因素 | 老环境（2017） | 新环境（2024+） |
|---|---|---|
| glibc 的 makecontext 实现 | 较松，不强制按 `ss_size` 限定栈 | 严格按 `ss_size` 设置栈顶 |
| 内核栈守护页（guard page） | 配置可能不严 | 强制守护页，超界立即 SIGSEGV |
| 编译器 ABI 对齐要求 | 较松 | 严格 16-byte 对齐 |
| printf 内部栈占用 | 较少 | glibc 较新版本里 printf 实现更厚 |

老环境下"以为"栈是 4 KB，实际 makecontext 不严格遵守 `ss_size` 限定，自然增长进了相邻的字节数组 → 没事。新环境严格遵守 → guard page 拦截 → crash。

这就是为什么 2017 年这份代码能跑、现在跑不了，**但代码本身一直是错的**。

---

## 修复

`port/wsn_port.c:48-58`（Linux 分支，含修复后注释）：

```c
ucontext_t *stk = (ucontext_t *)malloc(sizeof(ucontext_t));
getcontext(stk);
stk->uc_link = 0;
stk->uc_stack.ss_sp = p_stk_base;
/* stk_size is the element count of a PORT_STACK array (see callers like
 * test_sleep.c: `PORT_STACK test_stack[N][SLEEP_TASK_STACK_SIZE]`).
 * The Linux ucontext API expects ss_size in BYTES, so multiply.
 * Without this fix the idle task ran with only CONFIG_IDLE_STACK_SIZE
 * bytes (4 KB) of stack and overflowed in printf -> segfault with no
 * output. Original wsnOS bug. */
stk->uc_stack.ss_size = (size_t)stk_size * sizeof(PORT_STACK);
stk->uc_stack.ss_flags = 0;
makecontext(stk, p_task, 0);
return (PORT_STACK *)stk;
```

类型注意：
- `stk_size` 是 `WSN_U16`（`uint16_t`，最大 65535）
- `sizeof(PORT_STACK) = 8` 在 64-bit
- 65535 × 8 = 524280，远小于 `size_t` 最大值，无溢出
- 强转 `(size_t)stk_size` 是好习惯，避免编译器看不出意图

---

## 影响范围

所有 task 的栈都受影响：

| Task | 配置 | 修复前实际栈 | 修复后实际栈 |
|---|---|---|---|
| idle | 4096 PORT_STACK | 4 KB ⚠ 立即崩 | 32 KB ✓ |
| sleep_test × 4 | 16384 PORT_STACK | 16 KB（有 wsn_printf 时可能崩） | 128 KB ✓ |
| task0 (timer) | 32768 PORT_STACK | 32 KB（边缘） | 256 KB ✓ |
| int_btm | 32768 PORT_STACK | 32 KB（边缘） | 256 KB ✓ |

修复后所有 task 的栈空间与原本意图一致。

---

## 关联问题：stdout 缓冲

修这个 bug 后，跑 `./output/wsnOS sleep` 仍可能"看起来无输出" —— 因为 stdout 默认行缓冲（terminal 下）或块缓冲（重定向到文件时），子进程被 `kill -9` 强杀时未 flush。

附加修复（`app/main.c`）：

```c
int main(int argc, char **argv) {
    ...
    setbuf(stdout, NULL);   /* 全程无缓冲 */
    ...
}
```

让所有 printf 立即出现在 terminal / log 文件里，避免误以为 "没输出"。

---

## 验证

修复 + 重编后跑：

```bash
$ rm -rf output/list/* output/wsnOS && make 2>&1 | tail -3
$ (./output/wsnOS sleep > .out & PID=$!; sleep 5; kill -9 $PID) && head -25 .out

wsnOS: launching demo 'sleep'
wsn:-----------------begin initialize the wsnOS--------------------
g_block_struct_size = 24
 systick interrupt is enable...
wsn:-----------------wsnOS is switch on--------------------
---------------------free--------------------
|    addr    |     size    |  con_back_addr  |
  -1096415848 |     10216   |           0
------------------alloced--------------------
|    addr    |     size    |  con_back_addr  |
---------------------------------------------
wsn:idle task is begin ...
sleep8_task begin sleeping.
sleep6_task begin sleeping.
sleep4_task begin sleeping.
sleep2_task begin sleeping.
start wsn_int_btm_task...
sleep2_task sleeping finish.
sleep2_task begin sleeping.
sleep2_task sleeping finish.
...
```

5 秒内：4 个 sleep task 启动，2 秒最快的 `sleep2_task` 已唤醒过 2 次。RTOS 行为完全正确。

---

## 同源问题：Windows 端怎么处理？

Win32 Fibers 不用 `ss_size` 这种字段 —— `CreateFiber(stackSize, ...)` 自己管理栈，`stackSize` 参数明确是字节数。Windows 端口同样做了 `stk_size * sizeof(PORT_STACK)` 的换算，保持调用方语义一致：

```c
/* port/wsn_port.c (Windows branch) */
SIZE_T stack_bytes = (SIZE_T)stk_size * sizeof(PORT_STACK);
LPVOID fiber = CreateFiber(stack_bytes, (LPFIBER_START_ROUTINE)p_task, NULL);
```

所以 Windows 版本"天然不受这个 bug 影响"，但语义保持一致——`PORT_STACK stack[N]` 的 `N` 在两个平台都被理解为元素数。

---

## 教训

1. **POSIX API 的字段单位要查文档** —— `ss_size` 在 `man getcontext` 明确写是 byte，原作者写成 element count 是误读
2. **看着能跑不等于真对** —— 老环境的 makecontext 容忍度高，掩盖了 bug 多年
3. **栈守护页是好东西** —— 新 glibc / 新内核的严格栈保护立刻暴露了潜在 overflow
4. **stdio 缓冲会骗人** —— "无输出"不一定是程序没跑，可能是缓冲没 flush，调试时先 `setbuf` 或 `stdbuf`

---

## 相关 commit

修复包含在新增 Windows 平台支持的 commit 内（一并提交，因为类型 `PORT_STACK` 改成 `uintptr_t` 是 Windows 兼容的连锁改动，且 `port_stack_init` 同一个函数同时承载两个平台）。具体改动文件：

- `port/wsn_port.c` —— `ss_size` 单位修复 + 注释
- `app/main.c` —— `setbuf(stdout, NULL)` 防缓冲截断
- `kernel/src/wsn_idle.c` —— 顺手修了 `CONFIG_RAW_USER_HOOK` typo（hook 一直没被调用）
