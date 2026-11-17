#!/bin/bash
# Detached RDP verification: wait for apt, restart xrdp, loopback-test, screenshot.
LOG=/tmp/rdp_test.log
: > $LOG
echo "[$(date +%T)] waiting for apt to go idle..." >> $LOG
while pgrep -x apt-get >/dev/null 2>&1 || pgrep -x dpkg >/dev/null 2>&1; do sleep 5; done
echo "[$(date +%T)] apt idle. clearing stale state" >> $LOG

sudo pkill -f "Xorg :10" 2>/dev/null
pkill -f xfreerdp 2>/dev/null
pkill -f "Xvfb :99" 2>/dev/null
sleep 2
rm -f /tmp/.X99-lock

sudo systemctl restart xrdp
sleep 4
echo "xrdp=$(systemctl is-active xrdp) sesman=$(systemctl is-active xrdp-sesman)" >> $LOG
ss -lnt | grep 3389 >> $LOG 2>&1

echo "[$(date +%T)] starting headless client" >> $LOG
setsid nohup Xvfb :99 -screen 0 1600x900x24 > /tmp/xvfb.log 2>&1 &
sleep 3
setsid nohup env DISPLAY=:99 xfreerdp /v:127.0.0.1:3389 /u:jetson /p:yahboom /cert:ignore /w:1600 /h:900 > /tmp/xfreerdp2.log 2>&1 &
sleep 40

echo "--- xfce processes ---" >> $LOG
pgrep -af "xfce4-session|xfwm4|xfce4-panel|xfdesktop" >> $LOG 2>&1
echo "--- xfreerdp ---" >> $LOG
tail -10 /tmp/xfreerdp2.log >> $LOG 2>&1
echo "--- sesman ---" >> $LOG
sudo tail -15 /var/log/xrdp-sesman.log >> $LOG 2>&1
echo "--- screenshot ---" >> $LOG
DISPLAY=:99 scrot /tmp/xfce_shot.png >> $LOG 2>&1
ls -l /tmp/xfce_shot.png >> $LOG 2>&1

pkill -f xfreerdp 2>/dev/null
pkill -f "Xvfb :99" 2>/dev/null
echo "[$(date +%T)] DONE" >> $LOG
touch /tmp/rdp_test.DONE