#!/system/bin/sh

fail_num=0
timeout=5
cmd_set=0
cmd_id=1
target=(28 25)
index=(1 2)
name=("S2_USB0" "S2_UART1")

#send 0001 test
i=0
while [ $i -lt ${#target[@]} ]
do
    j=0
    data=$(printf '%02x%02x%02x%02x%02x%02x%02x' 0x00 0x64 0x00 0x05 $((${index[$i]}<<5 |${target[$i]})) $cmd_set $cmd_id)
    while [ $j -lt $timeout ]
    do
        ack=`dji_mb_ctrl -S test -R diag -o 1000000 -g 14 -t 0 -s 9 -c 0x55 $data`
        if [ $? -eq 0 ]; then
            break
        fi

        let j=j+1;
    done

    if [ $j -eq $timeout ]; then
        ((fail_num=$fail_num|$((1<<$i))))
        echo "the ${name[$i]} target=${target[$i]} index=${index[$i]} link test fail"
    else
        echo "the ${name[$i]} target=${target[$i]} index=${index[$i]} link test pass"
    fi

    let i=i+1;
done

#test s2 uart0 log
flight_latest=`cat /blackbox/flight_latest`
flight_file=$(printf '/blackbox/flight%04d/sdrs/' $flight_latest)
size=0
total=$(find $flight_file -name "SDRUART-*" -exec ls -l {} \;| cut -d " " -f5 )
for file_size in $total
do
    let size+=file_size;
done

if [ $size -eq 0 ]; then
    ((fail_num=$fail_num|$((1<<$i))))
    echo "the S2_UART0 link test fail"
else
    echo "the S2_UART0 link test pass"
fi
let i++;

#test s2 uart04 gfsk stick
tmp_file="/tmp/s2_uart4_test.tmp"
dji_mb_ctrl -S test -R diag -m 0 -o 1000000 -g 14 -t 0 -q 1 -s 7 -c ad -2 0009 > $tmp_file
if [ $? -eq 0 ]; then
    rsp_data=$(tail -n 1 $tmp_file)
    id_0=$(echo $rsp_data | busybox awk '{print $6}')
    id_1=$(echo $rsp_data | busybox awk '{print $7}')
    id_0_dec=$((16#$id_0))
    id_1_dec=$((16#$id_1))
    if [[ $id_0_dec -eq 0 && $id_1_dec -eq 0 ]]; then
        echo "the S2_UART4 link test get err code:$id_0_dec $id_1_dec"
        ((fail_num=$fail_num|$((1<<$i))))
        echo "the S2_UART4 link test fail"
    else
        echo "the S2_UART4 link test pass"
    fi
else
    ((fail_num=$fail_num|$((1<<$i))))
    echo "the S2_UART4 link test fail"
fi
let i++;

#get board id test
tmp_file="/tmp/modem_info.tmp"
dji_mb_ctrl -S test -R diag -g 14 -t 0 -s 9 -c 0x2c 544D190500000000 > $tmp_file
rsp_data=$(tail -n 2 $tmp_file)
id_0=$(echo $rsp_data | busybox awk '{print $9}')
id_1=$(echo $rsp_data | busybox awk '{print $10}')
id_2=$(echo $rsp_data | busybox awk '{print $11}')
id_3=$(echo $rsp_data | busybox awk '{print $12}')
id_0_dec=$((16#$id_0))
id_1_dec=$((16#$id_1))
id_2_dec=$((16#$id_2))
id_3_dec=$((16#$id_3))
if [[ $id_2_dec -eq 0 && $id_3_dec -eq 0 ]]; then
    ((fail_num=$fail_num|$((1<<$i))))
    busybox printf "the S2_HW_VER fail, board id: %02x.%02x.%02x.%02x\n" $id_3_dec $id_2_dec $id_1_dec $id_0_dec
else
    busybox printf "the S2_HW_VER pass, board id: %02x.%02x.%02x.%02x\n" $id_3_dec $id_2_dec $id_1_dec $id_0_dec
fi
let i++;

if [ $fail_num -eq 0 ]; then
    echo "PASS"
else
    echo "FAIL"
fi

exit $fail_num