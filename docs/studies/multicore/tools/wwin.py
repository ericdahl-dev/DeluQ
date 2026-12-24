import csv,sys,re,subprocess
f=sys.argv[1]; r=csv.reader(open(f)); h=next(r); rows=[[int(x) for x in l] for l in r]
names=subprocess.run(["c++filt"],input="\n".join(h),capture_output=True,text=True).stdout.splitlines()
names=[re.sub(r"\(.*?\)(?=_n|$)","",n).replace("AudioEngine::","AE::") for n in names]
def show(sel,t):
    n=len(sel); print(f"-- {t}: {n} windows, mean total {sum(r[1] for r in sel)/n/1000:.0f}k instr")
    for i in range(2,len(h),2):
        m=sum(r[i] for r in sel)/n/1000; c=sum(r[i+1] for r in sel)/n
        if m>=.3: print(f"   {m:8.1f}k {c:6.1f} calls  {names[i][:60]}")
rows=[r for r in rows if r[0]>100]
s=sorted(rows,key=lambda r:-r[1]); show(rows,"all"); show(s[:20],"worst 20"); show(s[20:300],"next to 1 %")
tot=sorted(r[1] for r in rows); print("median %d p99 %d p99.9 %d worst %d"%tuple(tot[int(len(tot)*q)] if q<1 else tot[-1] for q in(.5,.99,.999,1)))
print("worst at", [(r[0],r[1]//1000) for r in s[:20]])
