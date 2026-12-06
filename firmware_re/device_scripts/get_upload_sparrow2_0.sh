#!/system/bin/sh

setprop dji.sdrs_agent_service 0

# reboot slave chip
sleep 1
echo 0 > /sys/class/gpio/unexport
echo 0 > /sys/class/gpio/export
echo out > /sys/class/gpio/gpio0/direction
echo 0 > /sys/class/gpio/gpio0/value
sleep 1
echo 1 > /sys/class/gpio/gpio0/value

/system/bin/brload /tmp/encrypt/bootarea.img
[ $? -ne 0 ] && echo "loading bootarea failed" && exit 1

/system/bin/fastboot flash cmpu_ver /tmp/encrypt/pro_prak_rsa3k.pub.mon
[ $? -ne 0 ] && echo "fail to get cmpu ver" && exit 4

/system/bin/fastboot flash cmpu_kdr /tmp/encrypt/pro_prak_rsa3k.pub.mon
[ $? -ne 0 ] && echo "flash kdr failed" && exit 2

/system/bin/fastboot get_staged /tmp/encrypt/upload.bin
[ $? -ne 0 ] && echo "get upload.bin failed" && exit 3

exit 0
