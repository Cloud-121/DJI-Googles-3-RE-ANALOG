# Live on-air test: ESP32-S3 test transmitter (shell port from env TX_PORT, default /dev/ttyACM0) sends bars at gain 17, goggles status (burst_amp2_e4, color_locked) read 10x, canvas saved as PNG; ESP left stopped at gain 0.
# Usage: python3 live_colour_test.py 1   (arg = bars fields mode). Needs the colour-fix daemon running (decoder/README.md). Output: fix_<mode>.png in the current dir
# If the PNG is missing, convert /tmp/g3c.ppm by hand.
import serial,time,subprocess,sys,os
HERE=os.path.dirname(os.path.abspath(__file__))
s=serial.Serial(os.environ.get('TX_PORT','/dev/ttyACM0'),115200,timeout=0.5,write_timeout=2)
def c(x,w=1):
  s.reset_input_buffer();s.write((x+'\r\n').encode());time.sleep(w);return s.read(800).decode(errors='replace').replace('\x1b','').strip()
def st(): return subprocess.run("adb shell \"grep -E 'burst_amp2|color_locked' /data/local/tmp/odji/analog.status\"",shell=True,capture_output=True,text=True).stdout.strip()
c('bars gain 17')
for fm in sys.argv[1:]:
  c('bars fields '+fm); c('bars start',10)
  v=[st() for k in range(10)]
  subprocess.run('adb pull /data/local/tmp/odji/sdr-canvas.bin /tmp/g3c.bin >/dev/null; python3 -I '+HERE+'/canvas2ppm.py /tmp/g3c.bin /tmp/g3c.ppm >/dev/null; '+sys.executable+' -c "from PIL import Image;Image.open(\'/tmp/g3c.ppm\').save(\'fix_%s.png\')"'%fm,shell=True)
  print('fields',fm,'signal_db',v,flush=True)
  c('bars stop')
c('bars gain 0'); c('bars fields 1')
