# A/B grab of the goggles' picture with the ESP32 audio subcarrier off, then on at -25 dBc.
# Needs adb, pyserial, Pillow, canvas2ppm.py next to this file; env TX_PORT = ESP32-S3 shell port (default /dev/ttyACM0).
# usage: ab_capture.py OUTDIR  -- one ESP session (never sends h2): gain17 interlace1 offset0 amp100; 5 canvas snaps audio off then -25; saves PNG + status txt; ends bars stop, gain 0.
import serial,time,subprocess,sys,os
HERE=os.path.dirname(os.path.abspath(__file__))
from PIL import Image
OUT=sys.argv[1]; os.makedirs(OUT,exist_ok=True)
s=serial.Serial(os.environ.get('TX_PORT','/dev/ttyACM0'),115200,timeout=0.5,write_timeout=2)
def c(x,w=1.0):
  s.reset_input_buffer();s.write((x+'\r\n').encode());time.sleep(w);return s.read(1500).decode(errors='replace').replace('\x1b','').strip()
def adb(x): return subprocess.run(['adb','shell',x],capture_output=True,text=True).stdout
def st(): return adb("grep -E 'signal_db|burst_amp2|color_locked|link=|frames' /data/local/tmp/odji/analog.status").replace('\n',' ')
def grab(n):
  b='/tmp/g3_ab.bin';p='/tmp/g3_ab.ppm'
  subprocess.run('adb pull /data/local/tmp/odji/sdr-canvas.bin %s >/dev/null; python3 -I %s/canvas2ppm.py %s %s >/dev/null'%(HERE,b,p),shell=True)
  Image.open(p).convert('RGB').save('%s/%s.png'%(OUT,n))
log=open(OUT+'/status.txt','w')
try:
  for x in ('bars interlace 1','bars gain 17','bars offset 0','bars amp 100'): c(x)
  for tag,aud in (('off','bars audio 0'),('au25','bars audio 1 -25')):
    c(aud); c('bars start',8)
    for k in range(5):
      grab('%s_%d'%(tag,k)); l='%s_%d %s'%(tag,k,st()); print(l,flush=True); log.write(l+'\n'); log.flush(); time.sleep(3)
    c('bars stop',1)
finally:
  print(c('bars stop'));print(c('bars gain 0'));print(c('bars status')[:200])
