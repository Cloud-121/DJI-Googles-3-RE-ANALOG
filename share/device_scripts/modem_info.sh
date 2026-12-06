#!/system/bin/sh

# Author : Brian.Gao
# Created : Mar 5, 2019

cmd=$1
option=$2

tmp_file="/tmp/modem_info.tmp"

alias v1_sender="dji_mb_ctrl -S test -R diag"
alias awk="busybox awk"

parse_cps() {
     rsp_data=$(tail -n 1 $1)
     ret_code=$(echo $rsp_data | awk '{print $1}')
     role=$(echo $rsp_data | awk '{print $2}')
     state=$(echo $rsp_data | awk '{print $3}')

     if [ is$ret_code != is"00" ]; then
         echo "Get CPS Failed!"
         return -1
     fi

     case $role in
         00)
             role_str="UAV"
             ;;
         01)
             role_str="GND"
             ;;
         02)
             role_str="GLASS"
             ;;
         *)
             role_str="Unknown"
             ;;
     esac

     case $state in
         00)
             state_str="Idle"
             ;;
         01)
             state_str="Pair"
             ;;
         02)
             state_str="Connected"
             ;;
         03)
             state_str="Loss"
             ;;
         04)
             state_str="CP_ERR"
             ;;
         05)
             state_str="DSP_ERR"
             ;;
         06)
             state_str="AMT"
             ;;
         07)
             state_str="SEARCH"
             ;;
         08)
             state_str="RANDOM_ACCESS"
             ;;
         09)
             state_str="CP_HALT"
             ;;
         0a)
             state_str="L1C_ERR"
             ;;
         *)
             state_str="Unknown"
             ;;
     esac

     echo "Mode: $role_str  CPS: $state_str"
}

v1_ping() {
    case $1 in
        uav|UAV)
            v1_sender -g 9 -t 0 -s 0 -c 1 -0
            ;;
        gnd|GND)
            v1_sender -g 14 -t 0 -s 0 -c 1 -0
            ;;
        *)
            echo "Unsupport Target, Only support uav & gnd"
            ;;
    esac
}

get_cps_stat() {
    v1_sender -g 14 -t 0 -s 9 -c 0x55 0002 > $tmp_file
    rsp_data=$(tail -n 1 $tmp_file)
    cpstate=$(echo $rsp_data | awk '{print $3}')
    return $cpstate
}

judge_pair_result() {
    for i in $(busybox seq 1 50); do
        get_cps_stat
        cpstate=$?
        if [ $cpstate -eq 1 ]; then
            echo "enter into pairing state $cpstate check time $i"
            break
        fi
        echo sleep
        sleep 0.02
    done
    if [ $cpstate -eq 1 ]; then
        for i in $(busybox seq 1 120); do
            get_cps_stat
            cpstate=$?
            if [ $cpstate -eq 2 ]; then
                echo "$i connected"
                return
            else
               echo "$i not connected"
               sleep 0.5
            fi
        done
        echo "not connected, please try again"
    else
        echo "not enter into pairing state, please try again"
    fi
}

get_version() {
    v1_sender -g 14 -t 0 -s 0 -c 1 > $tmp_file
    rsp_data=$(tail -n 1 $tmp_file)
    cp_dd=$(echo $rsp_data | awk '{print $3}')
    cp_cc=$(echo $rsp_data | awk '{print $4}')
    cp_bb=$(echo $rsp_data | awk '{print $5}')
    cp_aa=$(echo $rsp_data | awk '{print $6}')
    ap_dd=$(echo $rsp_data | awk '{print $7}')
    ap_cc=$(echo $rsp_data | awk '{print $8}')
    ap_bb=$(echo $rsp_data | awk '{print $9}')
    ap_aa=$(echo $rsp_data | awk '{print $10}')
    mp_state=$(echo $rsp_data | awk '{print $14}')
    busybox printf "ap version: v%02d.%02d.%02d.%02d\n" $((16#$ap_aa)) $((16#$ap_bb)) $((16#$ap_cc)) $((16#$ap_dd))
    busybox printf "cp version: v%02d.%02d.%02d.%02d\n" $((16#$cp_aa)) $((16#$cp_bb)) $((16#$cp_cc)) $((16#$cp_dd))
    case $mp_state in
         00)
             state_str="engineering"
             ;;
         80)
             state_str="factory"
             ;;
         c0)
             state_str="product"
             ;;
         *)
             state_str="unknown"
             ;;
     esac
     echo "mp_state=$state_str"
}

clear_nvram() {
    rm -rf /cali/sdr/nvram/cp_nvram.bin
    rm -rf /cali/sdr/nvram/cp_nvram_bak.bin
    sync
    echo "Reboot ..."
    reboot
}

show_leakage_info() {
    v1_sender -g 14 -t 0 -s 0x09 -c 0x55 004303 > $tmp_file
    rsp_data=$(tail -n 1 $tmp_file)
    core_1=$(echo $rsp_data | awk '{print $2}')
    core_2=$(echo $rsp_data | awk '{print $3}')
    core_3=$(echo $rsp_data | awk '{print $4}')
    core_4=$(echo $rsp_data | awk '{print $5}')
    dbb_1=$(echo $rsp_data | awk '{print $6}')
    dbb_2=$(echo $rsp_data | awk '{print $7}')
    dbb_3=$(echo $rsp_data | awk '{print $8}')
    dbb_4=$(echo $rsp_data | awk '{print $9}')
    busybox printf "core raw: %02x %02x %02x %02x\n" $((16#$core_4)) $((16#$core_3)) $((16#$core_2)) $((16#$core_1))
    busybox printf "dbb raw: %02x %02x %02x %02x\n" $((16#$dbb_4)) $((16#$dbb_3)) $((16#$dbb_2)) $((16#$dbb_1))

    core=$((((($((16#$core_2)))<<24)) | ((($((16#$core_2)))<<16)) | ((($((16#$core_2)))<<8)) | (($((16#$core_1))))))
    power_core=$(echo "$core 0.8" | awk '{printf("%0.3f\n",$1*$2)}')
    echo "VDD_CORE current(mA): $core, volatge(V): 0.8, power(mW): $power_core"

    dbb=$((((($((16#$dbb_4)))<<24)) | ((($((16#$dbb_3)))<<16)) | ((($((16#$dbb_2)))<<8)) | (($((16#$dbb_1))))))
    power_dbb=$(echo "$dbb 0.8" | awk '{printf("%0.3f\n",$1*$2)}')
    echo "VDD_DBB current(mA): $dbb, volatge(V): 0.8, power(mW): $power_dbb"
}

show_temperature_info() {
    v1_sender -g 14 -t 0 -s 0x09 -c 0x55 004302 > $tmp_file
    rsp_data=$(tail -n 1 $tmp_file)
    temp_1=$(echo $rsp_data | awk '{print $2}')
    temp_2=$(echo $rsp_data | awk '{print $3}')
    temp_3=$(echo $rsp_data | awk '{print $4}')
    temp_4=$(echo $rsp_data | awk '{print $5}')
    busybox printf "temp raw: %02x %02x %02x %02x\n" $((16#$temp_4)) $((16#$temp_3)) $((16#$temp_2)) $((16#$temp_1))

    temp=$((((($((16#$temp_4)))<<24)) | ((($((16#$temp_3)))<<16)) | ((($((16#$temp_2)))<<8)) | (($((16#$temp_1))))))
    temp_data=$(echo "$temp 10" | awk '{printf("%0.3f\n",$1/$2)}')
    echo "VDD_CORE temp_data(C): $temp_data"
}

modem_info_help() {
    echo "Usage: modem_info.sh lmi_name"
    echo "       modem_info.sh ver            (show modem version)"
    echo "       modem_info.sh pair           (goto modem pairing state)"
    echo "       modem_info.sh auto           (enter pairing and report connect state at most 30 times)"
    echo "       modem_info.sh cps            (get cp state from cp directly)"
    echo "       modem_info.sh ping           (ping uav or gnd)"
    echo "       modem_info.sh reboot         (reset modem as normal mode)"
    echo "       modem_info.sh reverse        (reset modem as reverse mode)"
    echo "       modem_info.sh sysreboot      (reset sparrow2)"
    echo "       modem_info.sh clear          (clear modem nvram table)"
    echo "       modem_info.sh leakage        (show leakage info)"
    echo "       modem_info.sh temperature    (show temperature info)"
}

if [[ -z $cmd || $cmd = "-h" || $cmd = "-help" ]]; then
    modem_info_help
elif [ is$cmd == is"pair" -o is$cmd == is"auto" ]; then
    echo "Pair..."
    v1_sender -g 14 -t 0 -s 6 -c 0x2f -1 0x01 > $tmp_file
    judge_pair_result
elif [ is$cmd == is"reboot" ]; then
    echo "Reboot..."
    v1_sender -g 14 -t 0 -s 9 -c 0x55 0001
elif [ is$cmd == is"reverse" ]; then
    echo "Reverse..."
    v1_sender -g 14 -t 0 -s 9 -c 0x55 0000
elif [ is$cmd == is"cps" ]; then
    v1_sender -g 14 -t 0 -s 9 -c 0x55 0002 > $tmp_file
    parse_cps $tmp_file
elif [ is$cmd == is"ping" ]; then
    v1_ping $option
elif [ is$cmd == is"sysreboot" ]; then
    echo "Reset Modem!"
    v1_sender -g 14 -t 4 -s 0 -c 0x0B
elif [ is$cmd == is"ver" ]; then
    echo "Get version..."
    get_version
elif [ is$cmd == is"clear" ]; then
    echo "Clear nvram..."
    clear_nvram
elif [ is$cmd == is"leakage" ]; then
    echo "Show leakage info..."
    show_leakage_info
elif [ is$cmd == is"temperature" ]; then
    echo "Show leakage info..."
    show_temperature_info
else
    echo "cmd not support, please see help as follow:"
    modem_info_help
fi

