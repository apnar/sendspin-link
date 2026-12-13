"""spec.py WAV [START]: the strongest tones, level and L/R correlation of a 32-bit capture (48 kHz) from START, for
loopback tests (host side, numpy)."""
import sys,wave,numpy as np
w=wave.open(sys.argv[1]); ch=w.getnchannels(); d=np.frombuffer(w.readframes(w.getnframes()),dtype='<i4').reshape(-1,ch)/2**31
a=int(sys.argv[2]) if len(sys.argv)>2 else 60000
x=d[a:a+48000,0]
X=np.abs(np.fft.rfft(x*np.hanning(len(x)))); f=np.fft.rfftfreq(len(x),1/48000)
for i in np.argsort(X)[-10:][::-1]: print('%7.1f Hz  %6.1f dB'%(f[i],20*np.log10(X[i]/X.max())))
print('rms ch0 %.1f dBFS'%(20*np.log10(np.sqrt(np.mean(x**2))+1e-12)))
if ch>1: print('L-R corr %.3f'%np.corrcoef(d[a:a+48000,0],d[a:a+48000,1])[0,1])
v=(x*2**31).astype(np.int64)
print('low byte bits ever set:', hex(int(np.bitwise_or.reduce(v & 0xff))))
