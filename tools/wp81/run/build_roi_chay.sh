#!/bin/bash
# build_roi_chay.sh <apk> [giay]: doi ban build "WP8.1 core" cua HEAD, tai ve, cai va chay APK (kem framework Android). Build hong thi dung.
cd ~/Work/mi4win10/port81/tmp_megler; H=$(git -C ~/Work/megler-w10m rev-parse HEAD); R=
for i in $(seq 12); do R=$(gh run list -R namvunhatle/megler-w10m -w "WP8.1 core" -c $H -L 1 --json databaseId -q '.[0].databaseId'); [ -n "$R" ] && break; sleep 5; done
[ -z "$R" ] && { echo "khong thay build cua $H"; exit 1; }
gh run watch $R -R namvunhatle/megler-w10m --exit-status -i 5 >/dev/null 2>&1 || { echo "BUILD HONG $R"; gh run view $R -R namvunhatle/megler-w10m --log-failed | grep -iE 'error|unresolved' | cut -c1-260 | head -30; exit 1; }
D=$PWD/core_$R; for n in stage guest; do mkdir -p $D/$n; gh run download $R -R namvunhatle/megler-w10m -n $n -D $D/$n || exit 1; done
echo "BUILD $D"; JAVA=1 ~/Work/wp8-xap-linux/.venv/bin/python chay_app.py $D "$1" ${2:-30}
