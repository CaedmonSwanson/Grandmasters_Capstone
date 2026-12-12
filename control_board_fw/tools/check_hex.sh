#!/bin/sh
# check_hex.sh SREC_INFO FILE.hex - refuse a firmware image that upstream
# OpenOCD's psoc6 driver could reject or that would touch more than the main
# flash: every data record must lie in 0x10000000-0x100FFFFF (no supervisory
# flash, eFuse or 0x903x/0x905x metadata records), the CM0+ image must start at
# 0x10000000 and the CM4 application at 0x10020000.
set -eu
SREC_INFO=$1
HEX=$2
INFO=$("$SREC_INFO" "$HEX" -intel) || { echo "check_hex: $HEX is not a readable Intel HEX file" >&2; exit 1; }
echo "$INFO" | sed 's/^/  /'
RANGES=$(echo "$INFO" | sed -n 's/^Data: *//p; s/^  *\([0-9A-F]\{8\} - [0-9A-F]\{8\}\)$/\1/p')
[ -n "$RANGES" ] || { echo "check_hex: no data in $HEX" >&2; exit 1; }
BAD=$(echo "$RANGES" | while read -r LO DASH HI; do
    lo=$(printf '%d' "0x$LO"); hi=$(printf '%d' "0x$HI")
    if [ "$lo" -lt $((0x10000000)) ] || [ "$hi" -gt $((0x100FFFFF)) ]; then echo "$LO - $HI"; fi
done)
if [ -n "$BAD" ]; then
    echo "check_hex: outside the main flash: $(echo $BAD)" >&2
    exit 1
fi
echo "$RANGES" | grep -q '^10000000 - ' || { echo "check_hex: no CM0+ image at 10000000" >&2; exit 1; }
echo "$RANGES" | grep -q '^10020000 - ' || { echo "check_hex: no CM4 application at 10020000" >&2; exit 1; }
echo "check_hex: $HEX: main flash only, CM0+ at 10000000, CM4 at 10020000"
