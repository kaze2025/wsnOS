#!/usr/bin/env bash
# =============================================================================
# setup_mingw_linux.sh — 一键部署 MinGW-w64 交叉编译环境（Linux 端）
#
# 目的：让一台没有 mingw 工具链的 Linux 机器（Ubuntu/Debian）能交叉编译
#       wsnOS 的 Windows .exe 版本，**无需 root 权限，不污染系统**。
#
# 用法:
#   bash tools/scripts/setup_mingw_linux.sh                    # 默认装到 ~/wsnOS-mingw/
#   bash tools/scripts/setup_mingw_linux.sh --target ./toolchain/mingw-w64
#                                                       # 装到仓库内 (in-tree)
#   bash tools/scripts/setup_mingw_linux.sh --check           # 只检查不下载
#   bash tools/scripts/setup_mingw_linux.sh --clean           # 删除已部署的工具链
#
# 工作原理:
#   1. 用 apt-get download 拉取 5 个 deb 包到临时工作目录（不需要 sudo）
#   2. wget 单独重试下载失败的大包（apt 代理可能 timeout）
#   3. dpkg -x 解压到 --target 指定的目录
#   4. 建立 unsuffixed symlink (x86_64-w64-mingw32-gcc -> ...-gcc-posix)
#   5. 编一段 hello_win.c 验证工具链可用
#
# 系统要求:
#   - Ubuntu 18.04+ / Debian 10+ (基本任何近期发行版)
#   - 已 apt update 过
#   - 网络可达 archive.ubuntu.com (或镜像)
#   - 约 400 MB 磁盘空间
#
# 备选方案（脚本失败时手动操作）:
#   sudo apt install gcc-mingw-w64-x86-64    # 走系统 PATH，但需要 sudo
# =============================================================================

set -euo pipefail

# CLAUDE.md 规则：锁系统 PATH，子进程退出不影响用户原环境
export PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"
export PYTHONNOUSERSITE=1

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"

# 解析参数
TARGET=""
MODE="install"
while [[ $# -gt 0 ]]; do
    case "$1" in
        --target)
            TARGET="$2"
            shift 2
            ;;
        --check)
            MODE="check"
            shift
            ;;
        --clean)
            MODE="clean"
            shift
            ;;
        -h|--help)
            sed -n '2,30p' "$0"
            exit 0
            ;;
        *)
            echo "ERROR: unknown arg $1"
            exit 2
            ;;
    esac
done

# 默认装到用户家目录下（脱敏的通用名）
if [ -z "$TARGET" ]; then
    TARGET="$HOME/wsnOS-mingw"
fi

# 转绝对路径
TARGET="$(cd "$(dirname "$TARGET")" 2>/dev/null && pwd)/$(basename "$TARGET")" || TARGET="$TARGET"

GCC_BIN="$TARGET/usr/bin/x86_64-w64-mingw32-gcc"

print_header() {
    echo "================================================================"
    echo "  wsnOS Linux → Windows cross-compile toolchain setup"
    echo "================================================================"
    echo "  Mode    : $MODE"
    echo "  Target  : $TARGET"
    echo "  Script  : $0"
    echo "================================================================"
}

verify_toolchain() {
    if [ ! -x "$GCC_BIN" ]; then
        return 1
    fi
    # 用 cc 测试编一个最小程序确认工具链不只是文件存在还能跑
    local test_dir="$1"
    cat > "$test_dir/hello_win.c" <<'EOF'
#include <stdio.h>
#include <windows.h>
int main(void){
    LPVOID f = ConvertThreadToFiber(NULL);
    printf("toolchain OK fiber=%p\n", f);
    return 0;
}
EOF
    "$GCC_BIN" "$test_dir/hello_win.c" -o "$test_dir/hello_win.exe" 2>"$test_dir/cc.err"
    if [ ! -f "$test_dir/hello_win.exe" ]; then
        echo "ERROR: toolchain compile test failed:"
        cat "$test_dir/cc.err"
        return 1
    fi
    if ! file "$test_dir/hello_win.exe" | grep -q "PE32+ executable.*x86-64"; then
        echo "ERROR: output is not a 64-bit Windows PE:"
        file "$test_dir/hello_win.exe"
        return 1
    fi
    return 0
}

case "$MODE" in
    check)
        print_header
        if [ -x "$GCC_BIN" ]; then
            echo "[check] toolchain present:"
            "$GCC_BIN" --version | head -1
            CHECK_TMP="$REPO_DIR/.setup-mingw-check-tmp"
            mkdir -p "$CHECK_TMP"
            if verify_toolchain "$CHECK_TMP"; then
                echo "[check] PASS - $GCC_BIN works"
                rm -rf "$CHECK_TMP"
                exit 0
            else
                echo "[check] FAIL - $GCC_BIN exists but is not functional"
                rm -rf "$CHECK_TMP"
                exit 1
            fi
        else
            echo "[check] not installed at $TARGET"
            exit 1
        fi
        ;;

    clean)
        print_header
        if [ -d "$TARGET" ]; then
            echo "[clean] removing $TARGET ..."
            rm -rf "$TARGET"
            echo "[clean] DONE"
        else
            echo "[clean] $TARGET does not exist, nothing to do"
        fi
        exit 0
        ;;

    install)
        print_header
        ;;
esac

# 预检查：已存在就无需重装
if [ -x "$GCC_BIN" ]; then
    echo "[install] toolchain already present at $TARGET"
    "$GCC_BIN" --version | head -1
    echo "[install] use --clean first if you want to redeploy"
    exit 0
fi

# 工具检测
for cmd in apt-get dpkg wget file; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
        echo "ERROR: '$cmd' is required but not found in PATH"
        echo "       This script targets Debian/Ubuntu. On other distros,"
        echo "       install mingw-w64 manually and point MINGW_BIN at it."
        exit 1
    fi
done

# 工作目录用项目内，不用 /tmp（CLAUDE.md 规则）
WORK_DIR="$REPO_DIR/.setup-mingw-staging"
mkdir -p "$WORK_DIR"
trap 'rm -rf "$WORK_DIR"' EXIT

echo ""
echo "[install] step 1/4: downloading .deb packages (apt-get download, no sudo)..."
cd "$WORK_DIR"
PKGS="gcc-mingw-w64-x86-64 gcc-mingw-w64-base mingw-w64-x86-64-dev mingw-w64-common binutils-mingw-w64-x86-64"

# apt-get download 把 deb 放当前目录, 不安装
# 主大包 (~37MB gcc) 容易在代理后超时, 失败后用 wget 重试
apt-get download $PKGS 2>&1 | tail -20 || true

# 检查每个包都下来了，缺哪个用 wget 抢救
for pkg in $PKGS; do
    if ! ls "${pkg}"_*.deb >/dev/null 2>&1; then
        echo "[install] $pkg missing, retrying via wget..."
        # 通过 apt-cache 拿 deb 文件名 + URL
        DEB_URL=$(apt-cache show "$pkg" 2>/dev/null | awk '/^Filename:/ {print $2; exit}')
        if [ -z "$DEB_URL" ]; then
            echo "ERROR: can't find $pkg in apt cache (apt update first?)"
            exit 1
        fi
        # 推断 mirror 前缀 (默认 archive.ubuntu.com)
        BASE_URL=$(awk '/^URIs?:/ {print $2; exit}' /etc/apt/sources.list 2>/dev/null | sed 's:/dists.*::' || true)
        [ -z "$BASE_URL" ] && BASE_URL="http://archive.ubuntu.com/ubuntu"
        wget -q --tries=3 --timeout=120 "${BASE_URL}/${DEB_URL}" || {
            echo "ERROR: wget failed for $pkg"
            echo "       URL: ${BASE_URL}/${DEB_URL}"
            exit 1
        }
    fi
done

echo ""
echo "[install] step 2/4: extracting .deb packages to $TARGET ..."
mkdir -p "$TARGET"
for deb in *.deb; do
    echo "  - $deb"
    dpkg -x "$deb" "$TARGET"
done

echo ""
echo "[install] step 3/4: creating unsuffixed symlinks ..."
cd "$TARGET/usr/bin"
# apt 装的 mingw 包里默认是 ...-gcc-posix / ...-gcc-win32 双版本, 没有
# 不带后缀的 ...-gcc, 系统通过 update-alternatives 管理。手动建 symlink
# 指向 POSIX 线程版本（更兼容）。
for suffix in gcc gcc-ar gcc-nm gcc-ranlib; do
    if [ -e "x86_64-w64-mingw32-${suffix}-posix" ]; then
        ln -sf "x86_64-w64-mingw32-${suffix}-posix" "x86_64-w64-mingw32-${suffix}"
    fi
done

echo ""
echo "[install] step 4/4: verifying ..."
"$GCC_BIN" --version | head -1

VERIFY_DIR="$WORK_DIR/verify"
mkdir -p "$VERIFY_DIR"
if verify_toolchain "$VERIFY_DIR"; then
    echo ""
    echo "================================================================"
    echo "  SUCCESS"
    echo "================================================================"
    echo "  Toolchain   : $TARGET"
    echo "  gcc binary  : $GCC_BIN"
    echo "  Disk used   : $(du -sh "$TARGET" | cut -f1)"
    echo ""
    echo "  Try it:"
    echo "    cd $REPO_DIR"
    echo "    make -f Makefile.mingw"
    echo ""
    echo "  Uninstall:"
    echo "    bash $0 --clean"
    echo "================================================================"
else
    echo ""
    echo "ERROR: verification failed; rolling back."
    rm -rf "$TARGET"
    exit 1
fi
