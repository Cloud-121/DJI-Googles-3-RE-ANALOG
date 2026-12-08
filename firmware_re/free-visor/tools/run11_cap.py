"""run11 capture: one ESP session, audio sweep, readback after each change, 4 dumps per setting.
ESP must already be booted + `bars h2` sent ONCE (done by hand). Goggles daemon stopped."""
import subprocess,time,sys,os
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from run11_espctl import Esp
OUT='iq_run11'
LOG=open('capture.log','a')
def log(*a): LOG.write(' '.join(map(str,a))+'\n'); LOG.flush(); print(*a,flush=True)
def adb(c,t=40): return subprocess.run(['adb','shell',c],capture_output=True,text=True,timeout=t)
plan=[('off','bars audio 0'),('m45','bars audio 1 -45'),('m25','bars audio 1 -25'),('m15','bars audio 1 -15'),('off2','bars audio 0'),('m25b','bars audio 1 -25')]
e=Esp()
try:
    adb('/data/local/tmp/s2_usb3_ctl bw 4; /data/local/tmp/s2_usb3_ctl tune 095e')
    for name,c in plan:
        log('SET',c,'->',e.cmd(c,8).strip().replace('\r\n',' | ')[-120:])
        st=e.cmd('bars status',5).split('\n')
        log('READBACK',[l.strip() for l in st if l.startswith(('ON AIR','off','  fields'))])
        time.sleep(2)
        for i in range(4):
            adb('/data/local/tmp/s2_usb3_ctl iq /data/local/tmp/odji/r11.bin 1e0000 00103100 04 ffff')
            subprocess.run(['adb','pull','/data/local/tmp/odji/r11.bin','%s/%s_%d.bin'%(OUT,name,i)],capture_output=True,timeout=40)
        log('CAP',name)
finally:
    log('STOP',e.cmd('bars stop',5).strip()[-60:])
    for c in ['bars audio 1 -25','bars gain 0','bars offset 0','bars amp 100']: log(c,'->',e.cmd(c,5).strip().replace('\r\n',' | ')[-80:])
    log('FINAL',[l for l in e.cmd('bars status',5).split('\n')[:3]])
    e.close()
