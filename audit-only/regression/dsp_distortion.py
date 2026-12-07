import pathlib
import numpy as np
R=48000
def read(folder,name):return np.fromfile(pathlib.Path(folder)/(name+".f32"),dtype="<f4").astype(float)
def db(x):return 10*np.log10(max(x,1e-30))
def spectrum(y):
    y=y[2*R:4*R]
    a=np.fft.rfft(y*np.hanning(len(y)))
    return np.fft.rfftfreq(len(y),1/R),abs(a)**2
def offharm(y,f0):
    f,p=spectrum(y)
    # 3-Hz tolerance around each expected harmonic. Relative spectral energy,
    # not a subjective metal/noise score.
    distance=abs(f-f0*np.round(f/f0))
    return db(p[distance>3].sum()/p.sum())
def ripple(y):
    rms=np.sqrt(np.mean(y[2*R:4*R].reshape(-1,R//20)**2,axis=1))
    return 20*np.log10(rms.max()/rms.min())
y=read("actual","echo")
a=np.flatnonzero(abs(y[R+1:3*R])>1e-6)+1
print("ECHO direct",y[R],"first_ms",a[0]/48,"nonzero",len(a),"largest_later",max(abs(y[R+1:3*R])),"off_tail",max(abs(y[3*R+R//50:])),"off_bypass",read("actual","echo_off")[R])
for i,f0 in enumerate((137,180,220)):
    for k in range(5):
        y=read("actual",f"male_{i}_{k}")
        target=f0 if k==4 else f0*2**(-8/12)
        print("MALE",f0,"mode",k,"offharm_db",round(offharm(y,target),4),"ripple_db",round(ripple(y),4))
    y=read("actual",f"male_production_{i}")
    print("MALE_PRODUCTION",f0,"offharm_db",round(offharm(y,f0*2**(-8/12)),4),"ripple_db",round(ripple(y),4))
for i,a in enumerate((.05,.15,.5)):
    y=read("actual",f"robot_{i}")[2*R:4*R]
    x=read("linear",f"robot_{i}")[2*R:4*R]
    # Remove gain change, leaving only shape error from nonlinear stage.
    gain=np.dot(x,y)/np.dot(x,x)
    error=y-gain*x
    print("ROBOT",a,"nonlinear_residual_db",round(db(np.dot(error,error)/np.dot(y,y)),4),"linear_peak",max(abs(x)),"actual_peak",max(abs(y)))
