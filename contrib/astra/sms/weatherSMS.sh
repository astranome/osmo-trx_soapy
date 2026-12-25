#!/bin/bash

# Weather SMS broadcast for a small Osmocom GSM network.
# Reads weather (via ussd_weather.sh) and sends it as SMS to a list of
# subscriber extensions through the osmo-msc VTY interface.
#
# Fill in TARGET_NUMBERS and SENDER with your own subscriber extensions.

# Absolute paths for cron use
PERL=/usr/bin/perl
TR=/usr/bin/tr
NC=/usr/bin/nc
MSC_VTY_IP="127.0.0.1"
MSC_VTY_PORT="4254"

# 0. Skip if osmo-msc is not running (avoid error log spam)
if ! pgrep -x "osmo-msc" > /dev/null; then
    echo "[-] OsmoMSC is not running. Skipping broadcast."
    exit 1
fi

# 1. Get weather text from the weather script
RAW_WEATHER=$(/usr/local/bin/ussd_weather.sh)

# 2. Strip emoji, collapse spaces
WEATHER=$(echo "$RAW_WEATHER" | $PERL -pe 's/[\x{1F300}-\x{1F6FF}\x{2600}-\x{26FF}]//g' | $TR -s ' ')

# Stop if the weather script returned nothing
if [ -z "$WEATHER" ]; then
    echo "[-] Weather script returned empty string. Exiting."
    exit 1
fi

# 3. List of subscriber extensions to send to
#    (placeholders -- put your own extensions here)
TARGET_NUMBERS=("EXT1" "EXT2" "EXT3")

# 4. Extension of an existing subscriber used as the sender
SENDER="SENDER_EXT"

echo "========================================="
echo "[$(date '+%Y-%m-%d %H:%M:%S')] Weather broadcast started"
echo "[*] Text to send: $WEATHER"

# 5. Feed commands to the MSC VTY console
(
echo "enable"
for num in "${TARGET_NUMBERS[@]}"; do
    echo "subscriber extension $num sms sender extension $SENDER send $WEATHER"
done
echo "exit"
) | $NC -w 3 $MSC_VTY_IP $MSC_VTY_PORT

if [ $? -eq 0 ]; then
    echo "[+] Broadcast done."
else
    echo "[-] Error connecting to OsmoMSC VTY."
fi
echo "========================================="
