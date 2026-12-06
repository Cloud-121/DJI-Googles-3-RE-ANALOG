#!/system/bin/sh

E3T_UART_NODE="/dev/ttyS1"
PIGEON_UART_NODE="/dev/ttyS2"
UART_LOG_FILE="/data/uart_test_log1.dat"
UART_TEST_DATA="uart link test `date`"

e3t_uart_rx()
{
    cat $1 &
}

pigeon_uart_tx()
{
    echo "p1 uart tx:"
    print "####################"
    print ${UART_TEST_DATA}
    print "####################"
    adb shell "echo '${UART_TEST_DATA}' > $1"
}

result_print()
{
    echo " e3t uart rx data is at" $1
    print "*********************"
    cat $1
    print "*********************"
    len=`wc -c $1 | busybox awk '{print $1}'`
    printf "len = %d\n" $len
    if [ $len -lt 40 ]; then
        echo "did not find result str"
        return 1
    else
        return 0
    fi
}

uart_test()
{
    #set baud rate
    busybox stty -F $1 ispeed 921600 ospeed 921600 cs8
    adb shell "busybox stty -F $2 ispeed 921600 ospeed 921600 cs8"

    e3t_uart_rx $1 > $3
    uart_pid1=$!
    echo "e3t uart rx pid $uart_pid1"

    pigeon_uart_tx $2
    sleep 1 && sync

    kill -9 $uart_pid1

    result_print $3
    return $?
}

#disable sdrs_agent service
setprop dji.sdrs_agent_service 0
sleep 1
flag=0

echo "\n=================================================="
echo "start sdrlog e3t uart5 test"
echo "=================================================="

rm -f $UART_LOG_FILE
uart_test $E3T_UART_NODE $PIGEON_UART_NODE $UART_LOG_FILE
if [ $? == 0 ]; then
	echo "sdrlog_e3t_uart5_test ok"
else
	flag=1
	echo "sdrlog_e3t_uart5_test error!"
	echo "sdrlog_link_to_p1_uart __fail"
fi


#enable sdrs_agent service
setprop dji.sdrs_agent_service 1

if [ $flag == 0 ]; then
    echo "test_sdrlog_e3t_uart5_link.sh success ..."
else
    echo "test_sdrlog_e3t_uart5_link.sh __fail ..."
fi

exit $flag
