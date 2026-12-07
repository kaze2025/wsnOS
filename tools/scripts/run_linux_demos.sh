#!/bin/sh
# 跑一遍 Linux 模拟器上所有"不用界面"的 demo，打印每个的退出码 + 日志尾巴。
#
#   bash tools/scripts/run_linux_demos.sh
#   wsl.exe -d Ubuntu -- bash -lc 'bash /mnt/d/.../tools/scripts/run_linux_demos.sh'
#
# 退出码 124 是**正常**的：这些 demo 都是无限循环，由 timeout 结束。
# 139 = 段错误；137 = 被 kill -9；其它非 0 都值得看一眼。
set -u

cd "$(dirname "$0")/../.." || exit 1

DEMOS="sleep slice sem eflags signal mqueue mutex timer cqueue mem fs"

for d in $DEMOS; do
    log="/tmp/wsnOS-$d.log"
    timeout 4 ./output/wsnOS "$d" > "$log" 2>&1
    st=$?
    lines=$(wc -l < "$log")
    echo "=== $d exit=$st lines=$lines"
    tail -c 200 "$log" | tr '\n' ' '
    echo
done
