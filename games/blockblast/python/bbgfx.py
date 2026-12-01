from bblogic import *
from kandinsky import fill_rect as F
def mix(a,b,t):return(int(a[0]+(b[0]-a[0])*t+.5),int(a[1]+(b[1]-a[1])*t+.5),int(a[2]+(b[2]-a[2])*t+.5))
def fp(A,B,t,m=1,d=1):return bytes(int(a+(b-a)*t*m/d+.5)for a,b in zip(A,B))
def pc(p,k):k*=3;return(p[k],p[k+1],p[k+2])
BG=(49,81,144);GAP=(14,27,59);EMP=(23,36,71);WH=(255,255,255);GOLD=(255,206,84);PNL=(24,37,72)
RU=tuple(tuple(c-48 for c in b"00C10011A:11A11B11A>121?;22?12A21?=23>43@31=<27>342:>352=>362@?171AA180BC19"[i:i+5])for i in range(0,75,5))
def mk(t,l,r,b,f,g):return bytes(t+t+mix(t,f,.5)+f+mix(f,g,.33)+mix(f,g,.67)+g+b+b+mix(b,GAP,.25)+l+l+r+r+mix(r,GAP,.2))
def hx(s,i):return tuple(int(s[j:j+2],16)for j in(i,i+2,i+4))
def ip(s):return(0,)+tuple(hx(s,i)for i in range(0,48,6))
C="62dbf508b3de0189b902719804b1d8039fd57798e33f66e02a50c8243e893e68d23558d0f59649f15810b54a028e3802de6201d54c00be80e38f55cd682ca6551e808553c57541c1f1c54be2a40abe8200a16502d5a702d18c0152c87f1a9e47147439116a2f169e3f148a3bd1595db92532920c1f64121bb51824a7071e"
PA=tuple(mk(*[hx(C,36*c+6*j)for j in range(6)])for c in range(7))+tuple(mk(mix(f,WH,.7),mix(f,WH,.3),mix(f,(150,165,205),.35),mix(f,(110,125,180),.5),f,mix(f,(185,195,230),.25))for f in(hx("d6e8ffffdeeedcfff0",i)for i in(0,6,12)))
def gs(S):
 D={};i=0
 while i<len(S):
  j=S.find(b"!",i)
  if j<0:j=len(S)
  D[chr(S[i])]=i+1;i=j+1
 return S,D
GB=gs(b"049$,u'DZhZD.&%9fxD%$.{D$$f{q.##9tZ.#.DtO##ZsZ'Dsf##fs9(t..t)ZsD9sf)OsD9sf)OsODsZ)OsODsZ)OsO9sZ)OsO9sf)OsO.t)ZsD#t.(t.#ZsO'Dsf##9tO%9tO#$fufv.#$9{D$%9yO%&.DZsfO.&!1+9$,SU#w.w.w.;t.$.t.$.t.$.t.$.t.$.t.$.t.$.t.$.t.$.t.$.t.$.t.$.t.$.t.$.t.$.t.$.t.$.t.!229$,m&DZsfO.%$9fxD$#9{9##ftZOZtf#9t9%9t9DsZ'fsDOsD'OsD.;.'ZsD,fs9+Dsf#*.fsO#*Zsf$)Ot9$(OtD%'ZtO&%.ZtO'$.ftD(#9u9)9ufVO{sO{sDe]!32:$,p&DZfrfO9%$9fxO$#9{O##ftZPft..t9&fsO9sf'DsO#1'DsO,Zs9*9Zsf#'Dvf.#'DuZ%'Dvf.#'.EOfsf.,ZsO,.sf9Q.(tOsO'.tDt.&Osf#uOEZtO#D{f#$Dyf.#%.OftfD%)/(!459$,w,=%+Otf%*9uf%*fuf%)Ovf%(9sZsf%'.fs.sf%'ZsD#sf%&DsZ$sf%%.t.$sf%%fsD%sf%$OsZ&sf%#9t.&sf%#fsD'sf%Otktg9O{uDO{uDDcft[9,9sf%,9sf%,9sf%,9sf%!539%,u9YP$D{r$D{r$D{r$DsD-DsD-DsD-DsD#9QD.&DsOfvO%D{qZ$DvZfuD#DtO%.Zsf#Dsf(t.-Zs9-OsD1)Zs9OsD(t.Dt9&Osf##ftZPftD##9{Z$$9fxZ%&DZfrfZ9&!63:%+u)/)%.OftZ9&$9fxD%#.fz9$#OsfD:Zsf$.sf'fs9#Ds9'9]9#Os-#frf%.9.(frZ#DftZ.%s[x9${rf.#uZ9/OtO#tZ'Dsf#fs.(fs#Zs)Zs.Os.(fs.Ds9'.t#.sf.&ZsZ##OtZPft9##.fzZ$$.fxO%&DZfrfO9&!729$,jNF.{s9{s9{s97sf#+DsD#+fs$*DsO$*fs.$)9sZ%)Zs9%(.sf&(OsD&(t.&'DsO''fs.'&9sZ(&fs9(%9sf)%ZsD)$.t.)$OsO*!84:$,u&.DZhZD.&%OyO%$O{O$#9uQu9##Osf.%.fsO##ZsD'DsZ##Zs9'9sZ##OsD'DsO##.sf.%.fs.#$9tZOZt9$%9y9%$9{9$#9tfFft9##ZsO'OsZ#.t)t.9sZ)Zs99sf)fs9#t9'9t##Zsf9%9fsZ##.vfv.#$9{9$%.ZwZ.%'.9F9.'!939$,s&9OfrfZD&%Oxf.$$Zzf$#9tfPZtD##ZsZ&9sf##t.'Os..sf(9sD.sf(9sO#t.'DsZ#fsZ&.fsZ#DtfEOftZ$f{qZ$.fwZfrZ&DZfrZ9#frZ-#sO-.sD#DsD'Ds.#9sf.%.frf#$fsfOEfsO#$9zf$%9xf.$&.OfsZD&");GG=gs(b"0+-#&B%9.%#9sf.##g9DqZ#9qO$Zq#9qD$Oq.Dq9$Oq.9qD$Zq##qZ#.g##Ot9#$9P9$!1'-#&4#/#Or9.Oq9#Dq9#Dq9#Dq9#Dq9#Dq9#Dq9#9O.!2*-#&?$.9.$#ZsO#9qO.Zq.9O.#Dq9&Zq#%DqD#$OqO$#ZqO%DuD9S.!3*-#&@$.:$#OsZ#.qZ.Oq9#9.#9q9$.ZqZ#$.ZqZ#&9qD9qD#9qD#fqfr.#.OZO.#!4+,#'C&fqO#%OrO#$9qOqO#$fZ.qO##Oq/qO#9qfPqZ9DvD&9qO#&.O9#!5*-$&B2$ftO#fZ;.#fO.9.$ftD#g9.fq#&Oq.fZ$Zq#DqgqO##9P9$!6*-#&B$.:$#.sf.#Zf/qO#qD#.$.qZrf..qf9DqZ#qO$Zq#fZ$g#DqgqD$9P9#!7*-#&=#2#Ou.9Ffq#%.qO#%Dq.#%fZ$$Dq9$$g%#9qD%#DO&!8+-#&B%9.%#Dsf9##qf.9qZ##qZ$g##DqOZq9##OqgqD#.qO$Zq#9qD$Zq.#fq[qZ##.OgO$!9*-#&A$.:$#Dsf#.qZ.DqD9qD$fZ.qZ#9qf#Osg$.D.[#ZO$qO#Oqgq.$9P.#!+**$(C$OZ%$Zf%EgE#v./Zf/#$Zf%$:%");GL=gs(b"1'.#'79PDOrZ#9qZ#9qZ#9qZ#9qZ#9qZ#9qZ#9qZ#9qZ$9.!2+.#'B#.OgO$#fqgqO#9qO#.r#.D.$fq#&9qZ#%.fq9#$.fqD$#.fqD%.rZQ.Dv9#3#!3+.#'C$O[D$#ZtZ#.qf$fq.#.%fq#%OfqD#%fr9#'Zq.9ZD$Oq9.rD9fq.#DtD#$.:.$")
CR=(b"*t`Uj**`.Ut)*`/t)#tjt&j.Ut&k##`-Ut%j-7Ut%j.jtU.j$tU8-`%`.`#`UKUu`-B7-j#jU-Uj#u`-U`-D7U`.`t#%jU8G7AUt$%t`7IK`%&jKIKt%&jK7HKt%&UL<Mj%&ji`t%",0,20,14,ip("e6b434e6ab22e9a81ae1a62abf9742866d46545e6d3d4e73"),0,10)
CB=(b"'x*tlt&y&}w)tlu&%jaWaj&jaUKV`jt#jX`t%`Xa[`jt$jaUKV`jt$$aK1Ka$aK1KU`tjA/Uj$j`0`U3AU`#j`K1AU`t##jUA3A`k`A4U`jA/K`$jU0`U4A`j`K4U`tt`K/AKA/KaK/M/7aA0`jt`A0`U/M/U`K/AL7/UjjU/KbK/V/U`j`U7.K`A0K`jU07`U.7b7.U`7.K`j`U7.K`jK.A`j#j`W`K.A`j#t`K.K`A0AaK07`U.7VK.A`U.A`j$`K.A`jK8K`)jK8K`%jU8A`K8A8U`A7A9`U=AU`K8K`%jU9`jK8K`%wjK8K`%jU8A`K8K8KU8K8A`U9B9K`K8K`%jU8A`jK8A`j#j`W`K8A`j#j`K8K`K8L7AK7AU8A`U8AaUA8V8A`j#t`K8A`jU9KbK8A`UA8KbU9U`K8KU:KU8A`U8A`j`K8K`A8KbUA8K`t`K9AKA9KaK9AKA9KaK8K`A9V8A`U8AMA8U`U9AKB8A`j#j`KGK`k`KGKUkKBK`KC`UC`UI`j`KHU`#$j`UKCKU`j$j`UKDKa#jKBU`UBK`UC`UGKU`#j`UKDKat#%jfj&tjej$jcjcjicj%tjej%",0,68,15,ip("fed669faba46e9a234aa6f2667330d55270e33262e192547"),0,10)
def R(X,Y,S,i,w,h,P,a,b):
 x=y=0;k=1
 while y<h:
  o=S[i]-35;o-=o>57;i+=1;c=o//b;n=o%b+1
  if c or a:F(X+x,Y+y,n,1,P[c]);k+=1
  x+=n
  if x>=w:x=0;y+=1;yield k;k=1
def Z(g):
 for k in g:pass
def tw(s,G):
 S,D=G;p=-ai(S[D[s[0]]+2])
 for c in s[:-1]:p+=ai(S[D[c]+4])/4
 i=D[s[-1]];return int(p+ai(S[i+2])+ai(S[i])+.5)
def gt(s,G,X,Y,f,g,b0=0,b1=0):
 S,D=G;p=-ai(S[D[s[0]]+2]);q=X;P=[mix(g,f,i/7)for i in range(8)]
 for c in s:
  i=D[c];w=ai(S[i]);h=ai(S[i+1]);x=int(X+p+ai(S[i+2])+.5);y=Y+ai(S[i+3]);p+=ai(S[i+4])/4
  if b1:
   if x>q:F(q,b0,x-q,b1-b0,g)
   F(x,b0,w,y-b0,g);F(x,y+h,w,b1-y-h,g)
  yield from R(x,y,S,i+5,w,h,P,b1,11);q=x+w
del mk,hx,ip,gs,C
