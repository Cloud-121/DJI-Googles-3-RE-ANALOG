#!/system/bin/sh

timeout=2000

while true;
do

usbfile="/proc/usb/devices"

bootrom=`grep ProdID=0040 $usbfile`
bootloader=`grep ProdID=d00d $usbfile`
brexist=`echo $bootrom | wc -w`
blexist=`echo $bootloader | wc -w`


if [ $brexist -gt 0 ] ; then
	echo ------$bootrom exist info $brexist
	brload /vendor/modem_firmware/pigeon/bootarea.img
fi

if [ $blexist -gt 0 ] ; then
	echo ------$bootloader exist info $blexist

	# For flexibility, We need an input pubkey to verify the signed firmware image header.
	# Now we use bootarea instead of a separate "pubkey.bin", to reduce maintenance costs.

	fastboot flash modem-pub_key /vendor/modem_firmware/pigeon/bootarea.img -T $timeout

	fastboot flash modem-share_info /vendor/modem_firmware/pigeon/info.img -T $timeout

	fastboot flash modem-rta7_nvram /vendor/modem_firmware/pigeon/rta7_nvram_r2.bin -T $timeout

	fastboot flash modem-rf_nvram /vendor/modem_firmware/pigeon/rf_nvram.bin -T $timeout

	fastboot flash modem-amt /vendor/modem_firmware/pigeon/amt.bin -T $timeout

	fastboot flash modem-package /vendor/modem_firmware/pigeon/cp.img -T $timeout

	fastboot flash modem-normal /vendor/modem_firmware/pigeon/normal.img -T $timeout
	sleep 5
fi

sleep 2;

done;
