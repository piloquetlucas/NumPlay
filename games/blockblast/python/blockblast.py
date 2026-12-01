from kandinsky import draw_string as DS
from ion import keydown as KD
from time import monotonic as T,sleep
from bbgfx import *
B=[0]*64;PC=[0]*3;sel=-1;gx=gy=ph=sc=sw=be=cm=sn=po=V=sl=0;GH=set();HL=set();pq=DR=0;DZ=0;DC={};AN=[];FR=set();RQ=[];J=[0];GP=[-1,0];SD=[];bx=[0]
SC=[mix(BG,WH,i/7)for i in range(8)];MV=((12,-1,-1),(13,0,-1),(14,1,-1),(18,-1,0),(20,1,0),(24,-1,1),(25,0,1),(26,1,1),(1,0,-1),(2,0,1),(0,-1,0),(3,1,0));AC=(42,43,44,4,52,17)
def dp(c,r):
 if c<0 or r<0 or c>7 or r>7:return
 k=r*8+c
 if k in HL:return PA[7+(c+r+ph)%3]
 if k in GH and V:
  c=PC[sel][1]
  if GP[0]!=c:GP[0]=c;GP[1]=fp(EMP*15,PA[c],.5)
  return GP[1]
 if B[k]:return PA[B[k]-1]
def gm(p,i,q,j):return mix(GAP,mix(pc(p,i)if p else GAP,pc(q,j)if q else GAP,.5),.5)
def pd(k):
 if not DR:return 0
 x,y,w,h=DR;X=7+20*(k%8);Y=28+20*(k//8);a=min(X+20,x+w)-max(X,x);b=min(Y+20,y+h)-max(Y,y)
 return(a*b+50)//100 if a>0 and b>0 else 0
def ce(k,f=0):
 if k in FR and not f:return
 c=k%8;r=k//8;l=pd(k);X=8+20*c;Y=29+20*r;p=dp(c,r)
 a=gm(dp(c-1,r),14,p,10);b=gm(p,14,dp(c+1,r),10);d=gm(dp(c,r-1),9,p,0);e=gm(p,9,dp(c,r+1),0);o=mix(GAP,mix(a,d,.5),.2)
 if l:
  t=DZ*l/4;a,b,d,e,o=[mix(v,PNL,t)for v in(a,b,d,e,o)]
  if p:
   q=DC.get((p,l))
   if not q:q=DC[(p,l)]=fp(p,PNL*15,DZ,l,4)
   p=q
 if p:
  for x,y,w,h,i in RU:i*=3;F(X+x,Y+y,w,h,(p[i],p[i+1],p[i+2]))
 else:F(X,Y,19,19,mix(EMP,PNL,DZ*l/4)if l else EMP)
 if k in GH and not V:q=(255,84,96);F(X,Y,19,2,q);F(X,Y+17,19,2,q);F(X,Y+2,2,15,q);F(X+17,Y+2,2,15,q)
 F(X-1,Y,1,19,a);F(X+19,Y,1,19,b);F(X,Y-1,19,1,d);F(X,Y+19,19,1,e)
 F(X-1,Y-1,1,1,o);F(X+19,Y-1,1,1,o);F(X-1,Y+19,1,1,o);F(X+19,Y+19,1,1,o)
def cs(R):
 X,Y,W,H=R;s=set()
 for k in range(64):
  x=7+20*(k%8);y=28+20*(k//8)
  if x<X+W and x+21>X and y<Y+H and y+21>Y:s.add(k)
 return s
def so(s):
 x=(200,245,291)[s];F(x-22,118,45,66,BG);F(x-6,184,13,12,BG);p=PC[s]
 if p:
  h=SH[p[0]];w=h[0];c=h[2:];q=PA[p[1]];X=x-(w*9+1)//2;h=h[1];Y=min(166-h*9//2,182-h*9)
  if s==sel:q=fp(BG*15,q,.35)
  else:
   for d,o in((2,(44,74,137)),(1,(34,62,128))):
    for v in c:F(X+9*(v%8)+d,Y+9*(v//8)+d,9,9,o)
  for v in c:
   a=X+9*(v%8);b=Y+9*(v//8);F(a,b,9,9,pc(q,4));F(a,b+2,8,3,pc(q,3));F(a,b,8,1,mix(pc(q,1),pc(q,8),.5));F(a,b+1,8,1,pc(q,1));F(a,b+8,9,1,pc(q,8));F(a+8,b,1,9,mix(pc(q,12),(0,0,40),.4))
 n=str(s+1);Z(gt(n,GL,x-tw(n,GL)//2,180,GOLD if s==sel else WH,BG))
def st(m=99):
 s=str(sw);n=len(s);x=247-n*21//2
 if len(SD)!=n:F(172,80,x-172,30,BG);F(x+n*21,80,320-x-n*21,30,BG);SD[:]=['']*n;m=99
 for j in range(n):
  if SD[j]!=s[j]:
   if not m:return 1
   S,D=GB;i=D[s[j]];X=x+j*21;w=ai(S[i]);h=ai(S[i+1]);a=int(X+(21-ai(S[i+4])/4)/2+ai(S[i+2])+.5);b=75+ai(S[i+3])
   F(X,80,a-X,30,BG);F(a+w,80,X+21-a-w,30,BG);F(a,80,w,b-80,BG);F(a,b+h,w,110-b-h,BG);Z(R(a,b,S,i+5,w,h,SC,1,11));SD[j]=s[j];m-=1
 return 0
def bt():
 s=str(be);x=315-tw(s,GG)
 if x!=bx[0]:F(172,24,148,20,BG);Z(R(x-22,27,*CR));bx[0]=x
 Z(gt(s,GG,x,27,(215,163,85),BG,28,42))
def scr():
 bx[0]=0;SD[:]=[];F(0,0,320,222,BG);F(5,26,164,164,(43,74,134));F(6,27,162,162,(31,52,96));F(7,28,161,161,GAP)
 for x in(5,168):F(x,26,1,1,BG);F(x,189,1,1,BG)
 for k in range(64):ce(k)
 for s in(0,1,2):so(s)
 st();bt()
def pv():
 global GH,HL,V
 o=GH|HL;GH=set();HL=set();V=0
 if sel>=0:
  s=SH[PC[sel][0]];GH=set(gy*8+gx+v for v in s[2:]);V=fits(B,s,gx,gy)
  if V:HL=fl(B,GH)[1]
 for k in o|GH|HL:ce(k)
def pj(P=0,tx=()):
 global po
 if P:
  X,Y,W,H=P;F(X,Y,W,H,(46,64,112));F(X+1,Y+1,W-2,H-2,PNL);yield 5
  for t in tx:yield from t
  po=T()+.75
 while RQ:ce(RQ.pop());yield 30
def pu(g):
 global po,pq,DR,DZ
 g='+'+str(g);u=tw(g,GG);v=u;r=3;h=2
 if cm>1:n=str(cm);w=74+tw(n,GB);v=max(w,u);r=2;h=3
 c=min(8,(v+55)//40*2);X=88-10*c;Y=29+20*r;W=20*c-1;H=20*h-1;y=Y-10+(H-40)//2;x=87-u//2
 tx=(R(87-w//2,y+13,*CB),gt(n,GB,87-w//2+74,y+1,WH,PNL),gt(g,GG,x,y+37,GOLD,PNL))if cm>1 else(gt(g,GG,x,Y+(H-10)//2-3,GOLD,PNL),)
 o=cs(pq)if pq else set()
 for k in RQ:o.add(k)
 DR=pq=(X-10,Y-10,W+20,H+20);DZ=.82;DC.clear();FR.clear()
 for k in range(r,r+h):
  for x in range(4-c//2,4+c//2):FR.add(k*8+x)
 RQ[:]=list((o|cs(DR))-FR);po=1e9;J[0]=pj((X,Y,W,H),tx)
def up():
 global po,pq,DR
 if pq:
  s=cs(pq)
  for k in RQ:s.add(k)
  DR=0;FR.clear();DC.clear();RQ[:]=list(s);J[0]=pj()
 po=pq=0
def pk(i):
 global sel,gx,gy
 o=sel;sel=i
 if o>=0:so(o)
 so(i);s=SH[PC[i][0]];a=gx=min(gx,8-s[0]);b=gy=min(gy,8-s[1]);d=99
 for y in range(9-s[1]):
  for x in range(9-s[0]):
   e=(x-a)**2+(y-b)**2
   if e<d and fits(B,s,x,y):d=e;gx=x;gy=y
 pv()
def au():
 for i in(0,1,2):
  if PC[i]and anyfit(B,SH[PC[i][0]]):pk(i);return
def pl():
 global sel,sc,cm,sn,be,GH,HL
 s=SH[PC[sel][0]][2:];o=gy*8+gx
 for v in s:B[o+v]=PC[sel][1]+1
 c=HL;GH=set();HL=set();n,L=fl(B);g=len(s)
 for v in s:ce(o+v)
 if n:
  for k in c:F(8+20*(k%8),29+20*(k//8),19,19,(244,248,255))
  if AN:
   for k in AN[0]:ce(k)
  for k in L:B[k]=0
  AN[:]=[c,0,T()+.02];cm+=1;sn=0;g+=80*n+(50*cm if cm>1 else 0)
 else:
  sn+=1
  if sn>2:cm=0
 sc+=g
 if sc>be:be=sc;bt()
 s=sel;PC[s]=0;sel=-1;so(s)
 if n:pu(g)
def lp(new=1):
 global B,PC,sel,sc,sw,cm,sn,GH,HL,po,pq,gx,gy,ph,DR,DZ,sl
 while 1:
  if new:B=[0]*64;sel=-1;sc=sw=cm=sn=po=sl=0;GH=set();HL=set();pq=DR=0;FR.clear();RQ[:]=[];J[0]=0;AN[:]=[];gx=gy=3;PC=newset(B);scr();au();hd={};pr=0;tp=T();new=0
  t=T();dx=dy=0
  for k,a,b in MV:
   if KD(k):
    if k in hd and t<hd[k]:continue
    hd[k]=t+(.042 if k in hd else .13);dx+=a;dy+=b
   elif k in hd:del hd[k]
  c=0
  for i in range(6):
   if KD(AC[i]):c|=1<<i
  h=c&~pr;pr=c
  if po and t>po:up()
  for i in range(3):
   if h>>i&1 and PC[i]and sel!=i:pk(i)
  if h&32 and sel>=0:o=sel;sel=-1;pv();so(o)
  if sel>=0 and(dx or dy):
   s=SH[PC[sel][0]];x=min(max(gx+dx,0),8-s[0]);y=min(max(gy+dy,0),8-s[1])
   if x!=gx or y!=gy:gx=x;gy=y;pv()
  if sel>=0 and h&24 and V:
   pl()
   if PC==[0]*3:
    PC=newset(B)
    for s in(0,1,2):so(s)
   if not any(p and anyfit(B,SH[p[0]])for p in PC):
    sw=sc;st();s="Score "+str(sc);J[0]=0;RQ[:]=[];FR.clear();po=pq=0;DR=(6,66,164,88);DZ=.9;DC.clear()
    for k in range(64):ce(k)
    DS("PLUS DE PLACE",22,80,WH,PNL);DS(s,87-5*len(s),102,GOLD,PNL);DS("OK: rejouer",32,124,(200,215,255),PNL)
    for w in(1,0,1):
     while(KD(4)or KD(52))==w:sleep(.02)
    DR=pq=0;new=1;continue
   au()
  if J[0]:
   b=120
   try:
    while b>0:b-=next(J[0])
   except StopIteration:J[0]=0
  if AN and t>=AN[2]:
   if AN[1]<2:
    z=(13,7)[AN[1]];o=(19-z)//2
    for k in AN[0]:
     if k in FR or pd(k):continue
     X=8+20*(k%8);Y=29+20*(k//8);F(X,Y,19,19,EMP);F(X+o,Y+o,z,z,(236,242,255))
    AN[1]+=1;AN[2]=t+.02
   else:
    for k in AN[0]:ce(k)
    AN[:]=[]
  if HL and t-tp>.055:
   tp=t;ph+=1
   for k in HL:
    if not pd(k):ce(k)
  if sl:sl=st(1)
  elif sw<sc:sw+=max(1,(sc-sw)//2);sl=st(1)
  sleep(.008)
lp()
