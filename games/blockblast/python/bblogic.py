from random import randrange
def ai(c):c-=35;return c-(c>57)
Q=b"#$G#'6#'J#,i#-5#7k#8K#Mm#Nb#7}*eY#zy#{1#,{#2L#55#6W$53'Lt)vH*?P#mH#t<#C5#_a#7~#X{#rb#vm#B}#t(#KK#cl#LY#jK#bI#Ln";SH=[];WT=[]
for i in range(0,111,3):
 n=(ai(Q[i])*91+ai(Q[i+1]))*91+ai(Q[i+2]);WT.append(n%5+2);n//=5;w=n%5+1;n//=5;h=n%5+1;n//=5
 SH.append(bytes([w,h]+[x+8*y for y in range(h) for x in range(w) if n>>y*w+x&1]))
TW=sum(WT)
del Q,i,n,w,h
def fits(b,s,x,y):
 o=y*8+x
 for i in range(2,len(s)):
  if b[o+s[i]]:return 0
 return 1
def anyfit(b,s):
 for y in range(9-s[1]):
  for x in range(9-s[0]):
   if fits(b,s,x,y):return x,y
def fl(b,g=()):
 n=0;s=set()
 for i in range(16):
  L=range(i*8,i*8+8)if i<8 else range(i-8,64,8)
  if all(b[k]or k in g for k in L):n+=1;s.update(L)
 return n,s
def newset(B):
 e=0
 for t in range(18):
  s=[]
  for i in(0,1,2):
   r=randrange(TW);j=0
   while r>=WT[j]:r-=WT[j];j+=1
   s.append(j)
  for q in range(0,18,3):
   b=B[:];ok=1
   for i in b"012021102120201210"[q:q+3]:
    S=SH[s[i-48]];p=anyfit(b,S)
    if not p:ok=0;break
    for v in S[2:]:b[p[1]*8+p[0]+v]=1
    for k in fl(b)[1]:b[k]=0
   if ok:e=s;break
  if ok:break
  if not e and any(anyfit(B,SH[i])for i in s):e=s
 if not e:e=s
 c=[0,1,2,3,4,5,6];c=[c.pop(randrange(len(c)))for i in(0,1,2)]
 return[[e[i],c[i]]for i in(0,1,2)]
