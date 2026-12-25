#!/bin/bash
# USSD Weather Script for Bryansk
# OsmoHLR passes IMSI as first argument, but we don't need it for weather

# Get weather from wttr.in for Bryansk (in Russian, short format)
# Format 2 gives: "Bryansk: 🌤 +15°C"
WEATHER=$(curl -s --max-time 3 "wttr.in/Bryansk?format=2&lang=ru" 2>/dev/null)

# If curl failed, provide fallback message
if [ $? -ne 0 ] || [ -z "$WEATHER" ]; then
    echo "Weather service unavailable"
    exit 0
fi

# USSD has limited character space (182 chars max in GSM 7-bit)
# Format 2 from wttr.in is already short enough
echo "$WEATHER"

exit 0

