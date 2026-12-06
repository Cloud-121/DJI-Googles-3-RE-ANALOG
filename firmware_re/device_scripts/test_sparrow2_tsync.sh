#!/system/bin/sh

flight_latest=`cat /blackbox/flight_latest`
flight_file=$(printf '/blackbox/flight%04d/sdrs' $flight_latest)
uart_file_latest=`cat $flight_file/idx/SDRUART_latest`
uart_file=$(printf '/blackbox/flight%04d/sdrs/SDRUART-%04d-%02d.log' $flight_latest $flight_latest $uart_file_latest)
cat $uart_file | busybox awk -F: 'BEGIN {pre=0;cnt=1;} /recv irq total cnt/ {if($3-pre==3) cnt++; pre=$3;} END {if(cnt>=3) {print "S2 time sync gpio test PASS";} else {print "S2 time sync gpio test FAIL";exit 1;}}'
exit 0
