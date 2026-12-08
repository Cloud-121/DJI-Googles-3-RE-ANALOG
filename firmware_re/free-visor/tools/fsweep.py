#!/usr/bin/env python3
"""On/off spectrum compare: for each RX frequency, grab the OpenDJI sdr-canvas picture with the
test transmitter stopped, then with it transmitting, and report how many 'spectrum-line' pixels appear.
Needs: adb (root, OpenDJI daemon running in analog mode), pyserial, Pillow, canvas2ppm.py next to this file.
Usage: fsweep.py MODE [FREQ_MHZ ...]      MODE = carrier | start (colour bars)
Env:   OUT=output dir (default ./sweep_out)   TX_PORT=serial port of the ESP32-S3 shell (default /dev/ttyACM0)"""
import serial,time,subprocess,sys,os
from PIL import Image
HERE=os.path.dirname(os.path.abspath(__file__))
OUT=os.environ.get('OUT','sweep_out'); os.makedirs(OUT,exist_ok=True)
s=serial.Serial(os.environ.get('TX_PORT','/dev/ttyACM0'),115200,timeout=0.5)
def cmd(c):
    s.reset_input_buffer(); s.write((c+'\r\n').encode()); time.sleep(0.8); return s.read(3000).decode(errors='replace').strip().replace('\n',' | ')[-200:]
def adb(c): return subprocess.run(['adb','shell',c],capture_output=True,text=True).stdout
def tune(f): adb('echo "set-mode analog freq %d" >> /data/local/tmp/odji/analog.cmd'%f); time.sleep(3)
def grab(name):
    subprocess.run('adb pull /data/local/tmp/odji/sdr-canvas.bin %s/%s.bin >/dev/null; python3 -I %s/canvas2ppm.py %s/%s.bin %s/%s.ppm >/dev/null'%(OUT,name,HERE,OUT,name,OUT,name),shell=True)
    im=Image.open('%s/%s.ppm'%(OUT,name)).convert('RGB'); im.save('%s/%s.png'%(OUT,name)); os.remove('%s/%s.ppm'%(OUT,name)); os.remove('%s/%s.bin'%(OUT,name))
    px=im.load(); h=[]
    for x in range(14,522):
        n=0
        for y in range(40,150):
            r,g,b=px[x,y]
            if g>150 and b>150 and r<120: n+=1
        h.append(n)
    return h
mode=sys.argv[1] if len(sys.argv)>1 else 'carrier'
print(cmd('bars gain 17'))
res={}
for f in [int(a) for a in sys.argv[2:]] or [5520,5536,5552,5568,5584,5600,5616]:
    tune(f)
    print(cmd('bars stop')[:30]); time.sleep(2); off=grab('f%d_off'%f)
    print(cmd('bars '+mode)[:120]); time.sleep(2.5); on=grab('f%d_on'%f)
    d=[a-b for a,b in zip(on,off)]; i=max(range(len(d)),key=lambda k:d[k])
    st=adb('grep signal_db /data/local/tmp/odji/analog.status').strip()
    print('RX %d: biggest on-off bar rise %+d px at column %d (of 508, centre 254 = %d MHz; 15.36 MHz wide) mean rise %.1f %s'%(f,d[i],i,f,sum(d)/len(d),st),flush=True)
print(cmd('bars stop')[:30]); print(cmd('bars gain 0')[:30])
