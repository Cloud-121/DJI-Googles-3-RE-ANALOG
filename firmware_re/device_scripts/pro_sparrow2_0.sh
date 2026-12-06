setprop dji.sdrs_agent_service 0

# reboot slave chip
echo 0 > /sys/class/gpio/unexport
echo 0 > /sys/class/gpio/export
echo out > /sys/class/gpio/gpio0/direction
echo 0 > /sys/class/gpio/gpio0/value
sleep 1
echo 1 > /sys/class/gpio/gpio0/value

brload /tmp/encrypt/bootarea.img
[ $? -ne 0 ] && echo "loading bootarea failed" && exit 1

fastboot flash cmpu_pro /tmp/encrypt/bootarea.img
[ $? -ne 0 ] && echo "change production failed" && exit 8

fastboot reboot
[ $? -ne 0 ] && echo "reboot failed" && exit 7

setprop dji.sdrs_agent_service 1

exit 0
