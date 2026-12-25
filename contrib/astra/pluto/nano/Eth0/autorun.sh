#!/bin/sh
LOG=/tmp/autorun.log
{
echo "=== autorun start ==="
killall osmo-trx-pluto 2>/dev/null

# --- 0. выбор режима: host (свисток) или gadget (RNDIS) ---
mount -t debugfs none /sys/kernel/debug 2>/dev/null
echo host > /sys/kernel/debug/usb/ci_hdrc.0/role
i=0; while [ $i -lt 10 ]; do [ -e /sys/class/net/eth0 ] && break; sleep 1; i=$((i+1)); done

if [ -e /sys/class/net/eth0 ]; then
  ifconfig eth0 192.168.1.200 netmask 255.255.255.0 up
  BIND=192.168.1.200;  REMOTE=192.168.1.55     # Pluto eth0 -> неттоп atom
  MODE=ethernet
else
  echo gadget > /sys/kernel/debug/usb/ci_hdrc.0/role
  BIND=192.168.2.1;    REMOTE=192.168.2.10     # старый добрый RNDIS
  MODE=rndis
fi
echo "mode=$MODE"

# --- 1. библиотеки ---
tar -xaf /mnt/jffs2/osmo-libs.tar.gz -C /usr/lib 2>/dev/null || \
  gunzip -c /mnt/jffs2/osmo-libs.tar.gz | tar -xf - -C /usr/lib
echo "libs rc=$?"

# --- 2. бинарник ---
unzip -p /mnt/jffs2/osmo-trx-pluto.zip > /tmp/osmo-trx-pluto 2>/dev/null
[ -s /tmp/osmo-trx-pluto ] || unzip -o /mnt/jffs2/osmo-trx-pluto.zip -d /tmp/
chmod +x /tmp/osmo-trx-pluto

# --- 3. конфиг-копия с IP под режим ---
sed -e "s/^ bind-ip .*/ bind-ip $BIND/" \
    -e "s/^ remote-ip .*/ remote-ip $REMOTE/" \
    /mnt/jffs2/osmo-trx-pluto.cfg > /tmp/osmo-trx-pluto.cfg
grep -E "bind-ip|remote-ip" /tmp/osmo-trx-pluto.cfg

/tmp/osmo-trx-pluto -C /tmp/osmo-trx-pluto.cfg &
echo "pid=$!"

sleep 3
ps | grep osmo-trx | grep -v grep
} > $LOG 2>&1
