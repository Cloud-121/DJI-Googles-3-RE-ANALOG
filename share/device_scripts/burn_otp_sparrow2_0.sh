#!/system/bin/sh

/system/bin/fastboot flash cmpu_otp /tmp/encrypt/otp.sec
[ $? -ne 0 ] && echo "cmpu otp failed" && exit 5

/system/bin/fastboot reboot
[ $? -ne 0 ] && echo "reboot failed" && exit 6

setprop dji.sdrs_agent_service 1

exit 0
