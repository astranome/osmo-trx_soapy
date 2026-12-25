#!/bin/sh
LOG=/tmp/autorun.log
{
echo "=== autorun start ==="
killall osmo-trx-pluto 2>/dev/null

# 1. Библиотеки из архива -> /usr/lib (rootfs в RAM)
tar -xaf /mnt/jffs2/osmo-libs.tar.gz -C /usr/lib 2>/dev/null || \
  gunzip -c /mnt/jffs2/osmo-libs.tar.gz | tar -xf - -C /usr/lib
echo "libs rc=$?"

# 2. Бинарник из zip -> /tmp и старт
unzip -p /mnt/jffs2/osmo-trx-pluto.zip > /tmp/osmo-trx-pluto 2>/dev/null
[ -s /tmp/osmo-trx-pluto ] || unzip -o /mnt/jffs2/osmo-trx-pluto.zip -d /tmp/
chmod +x /tmp/osmo-trx-pluto
/tmp/osmo-trx-pluto -C /mnt/jffs2/osmo-trx-pluto.cfg &
echo "pid=$!"

sleep 3
ps | grep osmo-trx | grep -v grep
} > $LOG 2>&1
