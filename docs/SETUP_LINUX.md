# Linux 端开发环境一键部署

为 wsnOS 准备 Linux 上的**交叉编译 Windows .exe** 环境，全程**无需 root**，**不污染系统**。

如果只编 Linux 版（不编 Windows），系统自带的 GCC 就够，跳过本文档直接看 [BUILDING.md](BUILDING.md) §3。

---

## 1. 快速开始（一键脚本）

```bash
cd wsnOS-src/            # 解压源码包后进入仓库根目录
bash tools/scripts/setup_mingw_linux.sh
```

约 1-2 分钟（取决于网速），完成后会打印：

```
================================================================
  SUCCESS
================================================================
  Toolchain   : /home/<you>/wsnOS-mingw
  gcc binary  : /home/<you>/wsnOS-mingw/usr/bin/x86_64-w64-mingw32-gcc
  Disk used   : 319M
  Try it:
    cd /path/to/wsnOS-src
    make -f Makefile.mingw
```

接下来直接：

```bash
make -f Makefile.mingw
```

会自动找到刚部署的工具链（`Makefile.mingw` 内置多路径搜索，详见下文）。

---

## 2. 脚本能做什么

| 模式 | 命令 | 作用 |
|---|---|---|
| 安装（默认） | `bash tools/scripts/setup_mingw_linux.sh` | 装到 `$HOME/wsnOS-mingw/`，含 GCC + binutils + 头文件 + libstdc++ |
| 自定义位置 | `bash tools/scripts/setup_mingw_linux.sh --target ./toolchain/mingw-w64` | 装到仓库内（多人共享时方便） |
| 自定义位置 | `bash tools/scripts/setup_mingw_linux.sh --target ~/.cache/mingw` | 任意路径 |
| 检查 | `bash tools/scripts/setup_mingw_linux.sh --check` | 不下载，只验证是否已部署 + 能编 |
| 卸载 | `bash tools/scripts/setup_mingw_linux.sh --clean` | 删除已部署的工具链目录 |
| 帮助 | `bash tools/scripts/setup_mingw_linux.sh --help` | 打印用法 |

---

## 3. 系统要求

| 项 | 要求 |
|---|---|
| 发行版 | **Debian 10+ / Ubuntu 18.04+**（脚本用 `apt-get download`） |
| 网络 | 能访问 `archive.ubuntu.com` 或镜像 |
| 工具 | `apt-get` / `dpkg` / `wget` / `file`（基本都自带） |
| 磁盘 | ~400 MB（包下载 + 解压） |
| 权限 | **普通用户**，**不需要 sudo** |

> **非 Debian/Ubuntu** 系统（CentOS / Arch / Fedora 等）：脚本不能直接跑，参见下面"手动方案 B" 或 "手动方案 C"。

---

## 4. 工作原理

脚本分 4 步：

### Step 1: 下载 5 个 .deb 包到工作目录

```
gcc-mingw-w64-x86-64          ~37 MB（含交叉 gcc binary）
gcc-mingw-w64-base            ~180 KB（基础脚本）
mingw-w64-x86-64-dev          ~3.5 MB（Windows API 头文件）
mingw-w64-common              ~4.9 MB（CRT 启动文件）
binutils-mingw-w64-x86-64     ~2.7 MB（mingw32-ld / ar / etc）
```

用 `apt-get download` 拉到当前目录，不安装、不需要 sudo。

某些环境（公司代理）下 37MB 的 gcc 包容易超时，脚本会用 `wget --tries=3` 单独重试该包。

### Step 2: 解压到目标目录

```bash
for deb in *.deb; do
    dpkg -x "$deb" "$TARGET"
done
```

`dpkg -x` 只**解开 .deb 内容**到指定目录，**不动 dpkg 数据库**，所以系统层面看你**根本没装过这些包**。

### Step 3: 建立 symlink

apt 装的 mingw 默认是 `x86_64-w64-mingw32-gcc-posix` 和 `...-gcc-win32` 双版本（POSIX 线程模型和 Win32 线程模型），不带后缀的 `x86_64-w64-mingw32-gcc` 是通过 `update-alternatives` 管理的。

直接 `dpkg -x` 解压不会建这个 alternatives 链接，所以脚本手动 `ln -sf` 指向 POSIX 版本：

```bash
ln -sf x86_64-w64-mingw32-gcc-posix x86_64-w64-mingw32-gcc
```

POSIX 版本支持 std::thread / pthread，对 wsnOS（用 Win32 Fibers + CRITICAL_SECTION）来说和 win32 版本都行，选 POSIX 是因为兼容性更广。

### Step 4: 验证

脚本写一段最小 Win32 程序到临时文件夹，调用刚装的 gcc 编它：

```c
#include <stdio.h>
#include <windows.h>
int main(void){
    LPVOID f = ConvertThreadToFiber(NULL);
    printf("toolchain OK fiber=%p\n", f);
    return 0;
}
```

确认输出是 `PE32+ executable (console) x86-64, for MS Windows` 才算 SUCCESS。失败会**自动回滚**（删 $TARGET，避免半残留）。

---

## 5. 部署后 Makefile 怎么找工具链

`Makefile.mingw` 不依赖 `$PATH`，而是按以下顺序查找：

| 优先级 | 路径 |
|---|---|
| 1 | `MINGW_BIN=/explicit/path` 命令行覆盖 |
| 2 | `<repo>/toolchain/mingw-w64/usr/bin/` (in-tree 部署) |
| 3 | `$HOME/wsnOS-mingw/usr/bin/` (脚本默认位置) |
| 4 | `$HOME/claude-tools/mingw-w64/usr/bin/` (legacy 位置，向后兼容) |
| 5 | `/usr/bin/` (系统 apt install 装的) |

任一找到就用。**不动 `$PATH`，不动 `~/.bashrc`，不写任何配置文件**。

想强制用某个：

```bash
make -f Makefile.mingw MINGW_BIN=/path/to/your/mingw/bin
```

---

## 6. 手动方案 A：用系统 apt（需要 sudo）

如果你**有 sudo 权限**且不介意全局装：

```bash
sudo apt update
sudo apt install gcc-mingw-w64-x86-64
```

之后 `make -f Makefile.mingw` 会自动找到 `/usr/bin/x86_64-w64-mingw32-gcc`。

优点：标准方式，apt 管理更新；缺点：占系统空间，不能多人共享单个工具链。

---

## 7. 手动方案 B：portable winlibs 工具链（任意 Linux 发行版）

如果不是 Debian/Ubuntu 系（apt 不可用），从社区 portable 发行版下：

| 源 | URL |
|---|---|
| **winlibs**（推荐，Brecht Sanders 维护） | https://winlibs.com/ |
| niXman builds | https://github.com/niXman/mingw-builds-binaries/releases |
| MinGW-w64 官方 | https://www.mingw-w64.org/downloads/ |

下载**含 GCC 的 Linux 主机版本**（不是 Windows 主机版本！注意是 host=Linux + target=Windows 的交叉版）。

> **注意**：winlibs 等社区版本主要分发 Windows-host 工具链（在 Windows 上跑、编 Windows 程序）。**Linux-host targeting Windows 的交叉版**主要来源是各发行版的 mingw-w64 包。如果找不到 Linux-host 交叉版，最稳的还是 apt（方案 A）或本脚本（方案默认）。

下载后解压，记下绝对路径（含 `bin/` 的那一级），调用 make 时传：

```bash
make -f Makefile.mingw MINGW_BIN=/path/to/portable/bin
```

---

## 8. 手动方案 C：MXE（M cross environment）

如果你需要更精细控制（自定义 GCC 版本、静态/动态、目标库），用 MXE 从源码编一份：

```bash
git clone https://github.com/mxe/mxe.git
cd mxe
make MXE_TARGETS='x86_64-w64-mingw32.static' gcc -j$(nproc)
# 几小时后...
export MINGW_BIN=$(pwd)/usr/x86_64-w64-mingw32.static/bin
```

适合工具链发行者，**不适合日常开发者**（编译耗时 > 1 小时）。

---

## 9. 卸载

```bash
bash tools/scripts/setup_mingw_linux.sh --clean
```

或者直接：

```bash
rm -rf ~/wsnOS-mingw
```

工具链是独立目录，删它**不动任何系统配置**。

---

## 10. 常见问题

### Q1: 脚本 step 1 报 "apt-get download failed" / 超时

**原因**：公司代理或网络限制。

**解决**：
1. 配置 apt 用代理：编辑 `/etc/apt/apt.conf.d/90proxy` 加 `Acquire::http::Proxy "http://proxy:port";`
2. 换 Ubuntu 镜像源：`/etc/apt/sources.list` 改用清华/阿里源
3. 直接 wget 手动下载（脚本 step 1 失败信息会显示具体 URL）

### Q2: 脚本完成了但 `make -f Makefile.mingw` 还说找不到 gcc

跑 `--check` 看脚本认为装在哪：

```bash
bash tools/scripts/setup_mingw_linux.sh --check
```

确认 `$HOME/wsnOS-mingw/usr/bin/x86_64-w64-mingw32-gcc` 真实存在。

如果存在但 make 找不到，可能是 Makefile.mingw 的 `wildcard` 找不到（路径有空格等）。直接指定：

```bash
make -f Makefile.mingw MINGW_BIN=$HOME/wsnOS-mingw/usr/bin
```

### Q3: 部署后能编 Linux 版吗？

可以。`make`（顶层）调系统 `gcc`，和这个脚本部署的 mingw 完全独立。

### Q4: 升级到新版 gcc-mingw-w64

`--clean` 删旧的，重跑 `setup_mingw_linux.sh`。脚本拿的是 apt cache 里当前可用的最新版本。

要更新更新 apt cache：

```bash
sudo apt update    # 这步要 sudo
bash tools/scripts/setup_mingw_linux.sh --clean
bash tools/scripts/setup_mingw_linux.sh
```

### Q5: Windows 端开发环境一键部署？

这个脚本是 Linux 端的。Windows 端原生编译需要 MSYS2，参见 [BUILDING.md §5](BUILDING.md#5-windows-端原生编译msys2备选)。MSYS2 安装也很简单（GUI 安装包 + 3 条 pacman 命令），暂未做成 PowerShell 脚本（PowerShell 默认禁运行脚本，体验不佳）。
