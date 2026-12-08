"""One-session ESP console helper for run11 (reuses run9d.py cmd(); adds readback, waits for prompt)."""
import serial,time,re
class Esp:
    def __init__(s,port='/dev/ttyACM1'):
        s.s=serial.Serial(port,115200,timeout=0.3,write_timeout=4)
    def cmd(s,c,w=6.0):
        s.s.reset_input_buffer(); s.s.write((c+'\r\n').encode())
        buf=b''; t=time.time()
        while time.time()-t<w:
            buf+=s.s.read(500)
            if buf.rstrip().endswith(b'~$ \x1b[m') or b'~$' in buf[-30:] and len(buf)>len(c)+6: break
        return re.sub(r'\x1b\[[0-9;]*m','',buf.decode(errors='replace'))
    def close(s): s.s.close()
