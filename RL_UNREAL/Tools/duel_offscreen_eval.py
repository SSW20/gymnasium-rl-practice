# Off-screen duel games (own process each): python off_eval.py <rounds> <tag> job... ; job = name|map|style|cvar=v,cvar=v
import subprocess,sys,time,re,os,collections
N=int(sys.argv[1]);tag=sys.argv[2];P=[]
EXE=r"E:/Relocated/Engines/Epic/UE_5.7/Engine/Binaries/Win64/UnrealEditor.exe"
PAR=int(os.environ.get('PAR','3'))  # games at once: six filled the 12 GB card and ran at 1-2 fps, three run at ~45
def start(j):
    name,mp,style,cv=j.split('|');log=f"E:/EL/RL_UNREAL/Saved/Logs/off_{tag}_{name}_{style}.log"
    if os.path.exists(log): os.remove(log)
    cmds=["duel.AutoPlayer 1","duel.AutoStyle "+style,"t.MaxFPS 60","r.ScreenPercentage 40","r.VSync 0"]+[c.replace('=',' ') for c in cv.split(',') if c]
    p=subprocess.Popen([EXE,"E:/EL/RL_UNREAL/RL_UNREAL.uproject",mp,"-game","-RenderOffscreen","-unattended","-nosound","-nosplash","-windowed","-ResX=640","-ResY=360","-abslog="+log,"-ExecCmds="+",".join(cmds)])
    print(name,style,p.pid,flush=True); return (name,style,log,p,time.time())
def read(l): return open(l,encoding='utf-8',errors='ignore').read() if os.path.exists(l) else ''
todo=list(sys.argv[3:]);open_=[]
while todo or open_:
    while todo and len(open_)<PAR: x=start(todo.pop(0)); P.append(x[:4]); open_.append(x)
    time.sleep(3)
    for x in list(open_):
        if len(re.findall('Display: DuelResult',read(x[2])))>=N or x[3].poll() is not None or time.time()-x[4]>float(os.environ.get('MAXS','1500')): x[3].kill(); x[3].wait(); open_.remove(x)
for name,style,log,p in P:
    s=read(log);rs=re.findall(r'Display: DuelResult (\w+) (?:\w+ )?boss=([\d.]+) player=([\d.]+)',s)
    b=re.findall(r'brainstats brain=(\S+) (.*)',s)
    d={k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',b[-1][1])} if b else {}
    att=re.findall(r'DuelBoss kind=0 action=(\d+)',s);a=[int(v) for v in att];at=[v for v in a if v>=5]
    c=collections.Counter(at);top=sum(v for _,v in c.most_common(2))/max(1,len(at))
    rep=sum(x==y for x,y in zip(at,at[1:]))/max(1,len(at)-1)
    T=[int(h)*3600+int(m)*60+float(q) for h,m,q in re.findall(r'-(\d\d)\.(\d\d)\.(\d\d):\d+\]\[[ \d]+\]LogTemp: Display: DuelResult',s)]
    fr=[(int(h)*3600+int(m)*60+int(q)+int(ms)/1e3,int(n)) for h,m,q,ms,n in re.findall(r'-(\d\d)\.(\d\d)\.(\d\d):(\d+)\]\[\s*(\d+)\]Log',s)]
    num=den=0
    for (t1,n1),(t2,n2) in zip(fr[len(fr)//3:],fr[len(fr)//3+1:]):
        if 0<t2-t1<3: num+=(n2-n1)%1000; den+=t2-t1
    r=max(1,d.get('rounds',0))
    print(f"{name} style{style} brain={b[-1][0] if b else '?'} rounds={d.get('rounds')} won={d.get('bosswins')} hit={100*d.get('bosshits',0)/max(1,d.get('bossblows',1)):.0f}% air={100*d.get('bosswhiffs',0)/max(1,d.get('bossblows',1)):.1f}% stopped={100*d.get('playerstopped',0)/max(1,d.get('playerblows',1)):.0f}% playerhits={d.get('playerhits',0)/r:.2f} kinds={len(c)} top2={100*top:.0f}% repeat={100*rep:.0f}% attacks/r={len(at)/r:.1f} moves/r={(len(a)-len(at))/r:.1f} sec/r={(T[-1]-T[0])/max(1,len(T)-1) if len(T)>1 else 0:.0f} fps={num/max(den,.1):.0f}",flush=True)
