// route6.cpp : negotiated-congestion router for three signal layers (F, L3, B), 0.1 mm grid, 45 degree moves.
// usage: route6 problem.txt out.txt seed iterations
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iostream>
#include <numeric>
#include <map>
#include <sstream>
#include <queue>
#include <random>
#include <string>
#include <vector>
using namespace std;
typedef pair<double,double> PT;
static const int NL=3; static const double ST=0.1;
int NX,NY,NN; double X0,Y0;
struct Cls{double w,clr;}; vector<Cls> C; double VR=0.25,VDR=0.15,HH=0.25; static const int NV_=2; double VC2[NV_]={0.15,0.21}; int vtOf[32]={0};
vector<vector<int16_t>> own; vector<int16_t> ownV2[NV_];            // [cls*NL+l]
vector<vector<uint8_t>> occ; vector<uint8_t> occV2[NV_],nearV; vector<int> vmk; int vme=0; vector<uint8_t> haloQ[NL],haloN[NL];
vector<float> hist[NL],histV;
struct CostG{array<float,NL> base; float via,bend; vector<uint8_t> m[NL];}; vector<CostG> G;
struct Rt{string name; int net,cls,grp,qn; bool plane; int reg; int neck=-1; double nrad=0; vector<int> zone; vector<vector<int>> comp; // layer*NN+node
  vector<vector<int>> path; vector<int> vias; bool ok=false; double cost=0;};
vector<Rt> R; vector<vector<uint8_t>> REG; vector<int> ztag; int zid=0; double HW=1.25,PFMAX=9,BENDX=1;
static inline int clsAt(const Rt&r,int l,int n){ if(r.neck<0)return r.cls; int o=own[r.cls*NL+l][n]; return (o==0||o==r.net)?r.cls:r.neck; }
inline double nx(int i){return X0+(i+0.5)*ST;} inline double ny(int j){return Y0+(j+0.5)*ST;}
static double segd(double px,double py,const PT&a,const PT&b){double dx=b.first-a.first,dy=b.second-a.second,L=dx*dx+dy*dy,t=L==0?0:max(0.0,min(1.0,((px-a.first)*dx+(py-a.second)*dy)/L));return hypot(px-a.first-t*dx,py-a.second-t*dy);}
static bool inside(double x,double y,const vector<PT>&P){bool c=false;size_t n=P.size();for(size_t i=0,j=n-1;i<n;j=i++)if((P[i].second>y)!=(P[j].second>y)&&x<(P[j].first-P[i].first)*(y-P[i].second)/(P[j].second-P[i].second)+P[i].first)c=!c;return c;}
static double pdist(double x,double y,const vector<PT>&P,bool filled){ if(filled&&P.size()>2&&inside(x,y,P))return 0;double d=1e9;size_t n=P.size();if(n==1)return hypot(x-P[0].first,y-P[0].second);if(n==2)return segd(x,y,P[0],P[1]);for(size_t i=0,j=n-1;i<n;j=i++)d=min(d,segd(x,y,P[j],P[i]));return d;}
static void blk(int16_t&o,int net){ if(net<0)o=-1; else if(o==0)o=net; else if(o!=net)o=-1; }
struct Obs{int mask,net;double r,clr;int kind;vector<PT>p;};  // kind 0 copper,1 hole/edge (no net),2 keepout track,4 keepout via (bits)
template<class Fn> void raster(const vector<PT>&P,double rad,Fn f,bool filled=true){double x0=1e9,y0=1e9,x1=-1e9,y1=-1e9;for(auto&q:P){x0=min(x0,q.first);x1=max(x1,q.first);y0=min(y0,q.second);y1=max(y1,q.second);}
  int i0=max(0,(int)floor((x0-rad-X0)/ST-1)),i1=min(NX-1,(int)ceil((x1+rad-X0)/ST+1)),j0=max(0,(int)floor((y0-rad-Y0)/ST-1)),j1=min(NY-1,(int)ceil((y1+rad-Y0)/ST+1));
  for(int j=j0;j<=j1;j++)for(int i=i0;i<=i1;i++){double d=pdist(nx(i),ny(j),P,filled);if(d<rad)f(j*NX+i,d);}}
// stamps
struct Off{int dx,dy;}; vector<vector<Off>> SN,SM[4]; vector<Off> VN,VMn[4],TV,NV,HAL; vector<vector<Off>> VtoT; // class pair lists
static vector<Off> disc(double r,double ox=0,double oy=0){vector<Off>v;int k=(int)ceil(r/ST)+1;for(int y=-k;y<=k;y++)for(int x=-k;x<=k;x++){double d=hypot((x-ox)*ST,(y-oy)*ST);if(d<r-1e-6)v.push_back({x,y});}return v;}
vector<vector<vector<Off>>> TT; vector<vector<vector<Off>>> TTm; // [c][c2] node discs, [c][c2] midpoint discs (offset +.5,+.5 and +.5,-.5 packed as 2 lists)
vector<vector<vector<Off>>> TTm2; vector<vector<Off>> T2V[NV_],T2Vm[NV_],T2Vm2[NV_],V2T[NV_]; vector<Off> V2V[NV_],VSELF;
vector<int> ep; int epoch=0;
static inline bool on(int i,int j){return i>=0&&j>=0&&i<NX&&j<NY;}
static void app(vector<uint8_t>&m,const vector<Off>&o,int n,int s){int i0=n%NX,j0=n/NX;for(auto&q:o){int i=i0+q.dx,j=j0+q.dy;if(!on(i,j))continue;int k=j*NX+i;if(ep[k]==epoch)continue;ep[k]=epoch;int v=m[k]+s;m[k]=v<0?0:v>255?255:v;}}
static void commit(Rt&r,int s){ // s=+1 add, -1 remove
  int nc=C.size();
  for(int c=0;c<nc;c++)for(int l=0;l<NL;l++){epoch++;auto&m=occ[c*NL+l];
    for(auto&p:r.path)for(size_t k=0;k<p.size();k++){if(p[k]/NN!=l)continue;int n=p[k]%NN,ca=clsAt(r,l,n);app(m,TT[c][ca],n,s);
      if(k+1<p.size()&&p[k+1]/NN==l){int d=p[k+1]%NN-n;if(clsAt(r,l,p[k+1]%NN)!=ca)ca=r.neck;if(d==NX+1)app(m,TTm[c][ca],n,s);else if(d==-NX-1)app(m,TTm[c][ca],p[k+1]%NN,s);else if(d==-NX+1)app(m,TTm2[c][ca],n,s);else if(d==NX-1)app(m,TTm2[c][ca],p[k+1]%NN,s);}}
    for(int v:r.vias)app(m,V2T[vtOf[r.cls]][c],v,s);}
  for(int vt=0;vt<NV_;vt++){ auto&occV=occV2[vt]; epoch++;for(auto&p:r.path)for(size_t k=0;k<p.size();k++){int n=p[k]%NN,ca=clsAt(r,p[k]/NN,n);app(occV,T2V[vt][ca],n,s);if(k+1<p.size()&&p[k+1]/NN==p[k]/NN){int d=p[k+1]%NN-n;if(d==NX+1)app(occV,T2Vm[vt][ca],n,s);else if(d==-NX-1)app(occV,T2Vm[vt][ca],p[k+1]%NN,s);else if(d==-NX+1)app(occV,T2Vm2[vt][ca],n,s);else if(d==NX-1)app(occV,T2Vm2[vt][ca],p[k+1]%NN,s);}}
  for(int v:r.vias)app(occV,V2V[max(vt,vtOf[r.cls])],v,s); }
  if(!(r.plane&&r.net==1)){epoch++;for(int v:r.vias)app(nearV,NV,v,s);}
  if(r.qn){for(int l=0;l<NL;l++){epoch++;auto&m=r.qn==1?haloQ[l]:haloN[l];for(auto&p:r.path)for(size_t k=0;k<p.size();k+=2)if(p[k]/NN==l)app(m,HAL,p[k]%NN,s);}}
}
// search
vector<float> gc; vector<int> stp; vector<uint8_t> par; int cur=0; // par: 0..7 dir, 8+l from layer l, 255 source
struct H{float f;int s;bool operator<(const H&o)const{return f>o.f;}};
static const int DX[8]={1,1,0,-1,-1,-1,0,1},DY[8]={0,1,1,1,0,-1,-1,-1};
vector<int> tgt; int tep=0; 
struct Res{bool ok;vector<int>path;int comp;bool drop;float cost;};
double PF=1; bool HARD=false; long expd=0; int MARG=120;
static Res search(Rt&r,const vector<int>&src,const vector<int>&todo,bool drop){ const auto&ownV=ownV2[vtOf[r.cls]]; const auto&occV=occV2[vtOf[r.cls]];
  // targets: nodes of the components in todo (marked tgt = tep, value comp in tcomp) or a plane via
  static vector<int> tc; if(tc.empty())tc.resize((size_t)NN*NL);
  tep++; vector<array<int,4>> box;
  for(int c:todo){array<int,4>b={INT_MAX,INT_MAX,INT_MIN,INT_MIN};for(int s:r.comp[c]){tgt[s]=tep;tc[s]=c;int n=s%NN,i=n%NX,j=n/NX;b[0]=min(b[0],i);b[1]=min(b[1],j);b[2]=max(b[2],i);b[3]=max(b[3],j);}box.push_back(b);}
  cur++; priority_queue<H> q; CostG&g=G[r.grp]; float mn=min({g.base[0],g.base[1],g.base[2]})*0.999f; const vector<uint8_t>*reg=drop?&REG[r.reg]:nullptr;
  auto h=[&](int n)->float{ if(drop)return 0; int i=n%NX,j=n/NX;float b=1e9;for(auto&t:box){float dx=max({t[0]-i,i-t[2],0}),dy=max({t[1]-j,j-t[3],0});float d=max(dx,dy)+0.41421f*min(dx,dy);b=min(b,d);}return b*mn*(float)HW;};
  for(int s:src){gc[s]=0;stp[s]=cur;par[s]=255;q.push({h(s%NN),s});}
  int16_t net=r.net; float pf=PF; long lim=0; int bi0=NX,bi1=0,bj0=NY,bj1=0; for(auto&c:r.comp)for(int s:c){int i=(s%NN)%NX,j=(s%NN)/NX;bi0=min(bi0,i);bi1=max(bi1,i);bj0=min(bj0,j);bj1=max(bj1,j);} bi0-=MARG;bi1+=MARG;bj0-=MARG;bj1+=MARG;
  while(!q.empty()){H t=q.top();q.pop(); if(t.s<0){int k=-t.s-1;Res o;o.ok=true;o.comp=-1;o.drop=true;o.cost=t.f;while(true){o.path.push_back(k);int p=par[k];if(p==255)break;if(p>=8)k=(p-8)*NN+k%NN;else k-=DY[p]*NX+DX[p];}reverse(o.path.begin(),o.path.end());return o;}
    int s=t.s,l=s/NN,n=s%NN;float gs=gc[s];if(t.f>gs+h(n)+1e-3f)continue;
    if(!drop&&tgt[s]==tep){Res o;o.ok=true;o.comp=tc[s];o.drop=false;o.cost=gs;int k=s;while(true){o.path.push_back(k);int p=par[k];if(p==255)break;if(p>=8)k=(p-8)*NN+k%NN;else k-=DY[p]*NX+DX[p];}reverse(o.path.begin(),o.path.end());return o;}
    if(drop&&(*reg)[n]&&vmk[n]!=vme&&(ownV[n]==0||ownV[n]==net)&&(!HARD||occV[n]==0)&&(par[s]<8||par[s]==255)){
      float vc=2+occV[n]*pf*4+histV[n]+(r.net==1?0:4.f*min<int>(nearV[n],3)); q.push({gs+vc,-s-1}); }
    expd++; if(++lim>12000000)break;
    int pd=par[s]; int i=n%NX,j=n/NX;
    int c=r.cls,nk=r.neck; const auto&ow=own[c*NL+l]; const auto&oc=occ[c*NL+l]; const auto&ow2=own[(nk<0?c:nk)*NL+l]; const auto&oc2=occ[(nk<0?c:nk)*NL+l]; const auto&m=g.m[l]; const auto&hq=r.qn==2?haloQ[l]:haloN[l];
    for(int d=0;d<8;d++){ float bend=0; if(pd<8){int k=abs(d-pd);if(k>4)k=8-k;if(k>2)continue;bend=(k==0?0:k==1?g.bend:g.bend*3.5f)*(float)BENDX;}
      int i2=i+DX[d],j2=j+DY[d];if(!on(i2,j2)||i2<bi0||i2>bi1||j2<bj0||j2>bj1)continue;int n2=j2*NX+i2;int o=ow[n2];bool nc=false;if(o!=0&&o!=net){if(nk<0||ztag[n2]!=zid)continue;o=ow2[n2];if(o!=0&&o!=net)continue;nc=true;}int mm=m[n2];if(mm==255)continue;int oo=nc?oc2[n2]:oc[n2];if(HARD&&oo)continue;
      float st=(d&1)?1.41421f:1.f; float x=g.base[l]*(mm/8.f)*(nc?1.3f:1.f); if(r.qn&&hq[n2])x*=2.2f;
      float cst=gs+bend+st*(x+pf*oo+hist[l][n2]); int s2=l*NN+n2;
      if(stp[s2]!=cur||cst<gc[s2]-1e-4f){stp[s2]=cur;gc[s2]=cst;par[s2]=d;q.push({cst+h(n2),s2});}}
    if(pd<8||pd==255){ if(vmk[n]!=vme&&(ownV[n]==0||ownV[n]==net)&&(!HARD||occV[n]==0)&&g.via<900){ float vc=g.via+occV[n]*pf*4+histV[n]+4.f*min<int>(nearV[n],3);
      for(int l2=0;l2<NL;l2++)if(l2!=l&&g.base[l2]<90){int cc=c,o=own[c*NL+l2][n];if(o!=0&&o!=net){if(nk<0||ztag[n]!=zid)continue;cc=nk;o=own[nk*NL+l2][n];if(o!=0&&o!=net)continue;}if(g.m[l2][n]==255)continue;int oo=occ[cc*NL+l2][n];if(HARD&&oo)continue;int s2=l2*NN+n;float cst=gs+vc+pf*oo;if(stp[s2]!=cur||cst<gc[s2]-1e-4f){stp[s2]=cur;gc[s2]=cst;par[s2]=8+l;q.push({cst+h(n),s2});}}}}
  }
  return Res{false,{},-1,false,0};
}
static bool route(Rt&r){ if(r.neck>=0){zid++;for(int n:r.zone)ztag[n]=zid;} vme++; r.path.clear();r.vias.clear();r.ok=true;r.cost=0; vector<int> src=r.comp[0],todo;for(size_t k=1;k<r.comp.size();k++)todo.push_back(k);
  bool drop=r.plane; 
  auto addp=[&](Res&o){ r.cost+=o.cost; for(size_t k=0;k+1<o.path.size();k++)if(o.path[k]/NN!=o.path[k+1]/NN)r.vias.push_back(o.path[k]%NN); if(o.drop)r.vias.push_back(o.path.back()%NN); r.path.push_back(o.path); for(int s:o.path)src.push_back(s); for(int v:r.vias){int i0=v%NX,j0=v/NX;for(auto&q:VSELF){int i=i0+q.dx,j=j0+q.dy;if(on(i,j))vmk[j*NX+i]=vme;}} };
  if(drop&&r.reg>=0&&r.comp.size()==1){Res o=search(r,src,{},true);if(!o.ok){r.ok=false;return false;}addp(o);return true;}
  if(drop){Res o=search(r,src,{},true);if(!o.ok)r.ok=false;else addp(o);}
  while(!todo.empty()){Res o=search(r,src,todo,false);if(!o.ok){r.ok=false;break;}addp(o);for(int s:r.comp[o.comp])src.push_back(s);todo.erase(find(todo.begin(),todo.end(),o.comp));}
  return r.ok; }
int it0=0; static int conflicts(Rt&r,bool mark){ auto&occV=occV2[vtOf[r.cls]]; int k=0; for(auto&p:r.path)for(int s:p){int l=s/NN,n=s%NN;int o=occ[clsAt(r,l,n)*NL+l][n];if(o){k++;if(mark)hist[l][n]+=(it0<8?1.f:3.f)*min(o,3);}} for(int v:r.vias)if(occV[v]){k++;if(mark)histV[v]+=5.f*min<int>(occV[v],3);} return k; }
// plain cost of a finished route: length, layer, halo, corners, vias, without the penalties of the negotiation
static double pure(Rt&r){ CostG&g=G[r.grp]; double c=0; for(auto&p:r.path){int pd=-1;for(size_t k=0;k+1<p.size();k++){int l=p[k]/NN,l2=p[k+1]/NN,n=p[k]%NN,n2=p[k+1]%NN;
    if(l!=l2){pd=-1;continue;} int dx=n2%NX-n%NX,dy=n2/NX-n/NX,d=0;for(;d<8;d++)if(DX[d]==dx&&DY[d]==dy)break; if(d==8)continue;
    if(pd>=0){int t=abs(d-pd);if(t>4)t=8-t;c+=t==0?0:t==1?g.bend:g.bend*3.5;} pd=d; bool nc=clsAt(r,l,n2)!=r.cls; const auto&hq=r.qn==2?haloQ[l]:haloN[l];
    c+=((d&1)?1.41421:1.0)*g.base[l]*(min<int>(g.m[l][n2],80)/8.0)*(nc?1.3:1.0)*(r.qn&&hq[n2]?2.2:1.0);}}
  for(int v:r.vias)c+=(r.plane&&r.net==1?2:min<double>(g.via,60)+4.*min<int>(nearV[v],3)); return c; }
static bool okStatic(Rt&r){ if(r.path.empty())return false; const auto&ownV=ownV2[vtOf[r.cls]]; for(auto&p:r.path)for(int s:p){int l=s/NN,n=s%NN;int o=own[clsAt(r,l,n)*NL+l][n];if(o!=0&&o!=r.net)return false;if(G[r.grp].m[l][n]==255)return false;}
  for(int v:r.vias)if(ownV[v]!=0&&ownV[v]!=r.net)return false;
  vector<char> hit(r.comp.size(),0); for(auto&p:r.path)for(int e:{p.front(),p.back()})for(size_t k=0;k<r.comp.size();k++)if(!hit[k]&&find(r.comp[k].begin(),r.comp[k].end(),e)!=r.comp[k].end())hit[k]=1; for(char h:hit)if(!h)return false; return true; }
int main(int ac,char**av){ ifstream f(av[1]); int seed=atoi(av[3]),iters=atoi(av[4]); mt19937 rng(seed); string t; vector<Obs> O; double t0=clock();
  struct Kp{int mask,grpmask;double fac;vector<PT>p;double rad;}; vector<Kp> K;
  auto poly=[&](int n){vector<PT>p(n);for(auto&q:p)f>>q.first>>q.second;return p;};
  struct Pend{int r;int mask;vector<PT>p;double rad;int newc;bool big=false;}; vector<Pend> pend; struct RegP{int reg;bool add;double grow;vector<PT>p;}; vector<RegP> rp; int nreg=0; vector<pair<int,vector<PT>>> hN; vector<PT> E; vector<vector<PT>> edges; vector<array<double,3>> holes; struct SH{int l,qn;vector<PT>p;double r;}; vector<SH> sh;
  while(f>>t){ if(t=="GRID"){f>>X0>>Y0>>NX>>NY;NN=NX*NY;}
    else if(t=="CLASS"){Cls c;f>>c.w>>c.clr;C.push_back(c);}
    else if(t=="COSTG"){CostG g;f>>g.base[0]>>g.base[1]>>g.base[2]>>g.via>>g.bend;G.push_back(g);}
    else if(t=="OBS"){Obs o;int n;f>>o.mask>>o.net>>o.r>>o.clr>>o.kind>>n;o.p=poly(n);O.push_back(o);}
    else if(t=="EDGE"){int n;f>>n;edges.push_back(poly(n));}
    else if(t=="HOLE"){array<double,3>h;f>>h[0]>>h[1]>>h[2];holes.push_back(h);}
    else if(t=="COST"){Kp k;int n;f>>k.mask>>k.grpmask>>k.fac>>k.rad>>n;k.p=poly(n);K.push_back(k);}
    else if(t=="REG"){RegP r;int n,a;f>>r.reg>>a>>r.grow>>n;r.add=a;r.p=poly(n);rp.push_back(r);nreg=max(nreg,r.reg+1);}
    else if(t=="HALO"){SH s;int n;f>>s.l>>s.qn>>s.r>>n;s.p=poly(n);sh.push_back(s);}
    else if(t=="RT"){Rt r;int pl;f>>r.name>>r.net>>r.cls>>r.grp>>r.qn>>pl>>r.reg;r.plane=pl;R.push_back(r);}
    else if(t=="NECK"){f>>R.back().neck>>R.back().nrad;}
    else if(t=="COMP"){R.back().comp.push_back({});}
    else if(t=="SHAPE"){Pend p;int n;f>>p.mask>>p.rad>>n;p.p=poly(n);p.r=R.size()-1;p.newc=R.back().comp.size()-1;pend.push_back(p);}
    else {fprintf(stderr,"? %s\n",t.c_str());return 1;} }
  int nc=C.size(); own.assign(nc*NL,vector<int16_t>(NN,0)); for(int q=0;q<NV_;q++)ownV2[q].assign(NN,0); vmk.assign(NN,0); if(C.size()>32)return 2; for(size_t c=0;c<C.size();c++)vtOf[c]=C[c].clr>.18; occ.assign(nc*NL,vector<uint8_t>(NN,0)); for(int q=0;q<NV_;q++)occV2[q].assign(NN,0); nearV.assign(NN,0); histV.assign(NN,0); ep.assign(NN,0);
  for(int l=0;l<NL;l++){haloQ[l].assign(NN,0);haloN[l].assign(NN,0);hist[l].assign(NN,0);}
  gc.resize((size_t)NN*NL);stp.assign((size_t)NN*NL,0);par.resize((size_t)NN*NL);tgt.assign((size_t)NN*NL,0);
  // board outline: everything outside or near the edge is blocked
  { vector<uint8_t> in(NN,0); for(int j=0;j<NY;j++)for(int i=0;i<NX;i++){bool c=false;for(auto&e:edges)if(inside(nx(i),ny(j),e))c=!c;in[j*NX+i]=c;}
    for(int k=0;k<NN;k++)if(!in[k]){for(auto&o:own)o[k]=-1;for(int q=0;q<NV_;q++)ownV2[q][k]=-1;}
    double mx=0;for(auto&c:C)mx=max(mx,c.w/2); for(auto&e:edges)for(size_t a=0,b=e.size()-1;a<e.size();b=a++){vector<PT>s={e[b],e[a]};raster(s,0.5+max(mx,VR)+.01,[&](int n,double d){for(int c=0;c<nc;c++)if(d<0.5+C[c].w/2+.004)for(int l=0;l<NL;l++)own[c*NL+l][n]=-1;if(d<0.5+VR+.004)for(int q=0;q<NV_;q++)ownV2[q][n]=-1;});} }
  double mxr=0;for(auto&c:C)mxr=max(mxr,c.w/2+c.clr);
  for(auto&o:O){ double M=max(mxr,VR+VC2[1])+o.r+max(0.0,o.clr)+.02; raster(o.p,M,[&](int n,double d){ d-=o.r;
      if(o.kind==0){ for(int c=0;c<nc;c++){double q=C[c].w/2+max(C[c].clr,o.clr)+.003;if(d<q)for(int l=0;l<NL;l++)if(o.mask>>l&1)blk(own[c*NL+l][n],o.net);} for(int q=0;q<NV_;q++)if(d<VR+max(VC2[q],o.clr)+.003)blk(ownV2[q][n],o.net);}
      else if(o.kind==1){ for(int c=0;c<nc;c++)if(d<C[c].w/2+o.clr+.003)for(int l=0;l<NL;l++)own[c*NL+l][n]=-1; if(d<VR+o.clr+.003)for(int q=0;q<NV_;q++)ownV2[q][n]=-1; }
      else { if(o.kind&2)for(int c=0;c<nc;c++)if(d<C[c].w/2+.003)for(int l=0;l<NL;l++)if(o.mask>>l&1)own[c*NL+l][n]=-1; if((o.kind&4)&&d<VR+.003)for(int q=0;q<NV_;q++)ownV2[q][n]=-1; } }); }
  for(auto&h:holes){vector<PT>p={{h[0],h[1]}};double q=h[2]+VDR+HH;raster(p,q+.01,[&](int n,double d){if(d<q-1e-4)for(int u=0;u<NV_;u++)ownV2[u][n]=-1;});}
  for(size_t g=0;g<G.size();g++)for(int l=0;l<NL;l++)G[g].m[l].assign(NN,8);
  for(auto&k:K)raster(k.p,max(k.rad,1e-6),[&](int n,double d){for(size_t g=0;g<G.size();g++)if(k.grpmask>>g&1)for(int l=0;l<NL;l++)if(k.mask>>l&1){int v=k.fac>=99?255:(int)lround(min(254.0,G[g].m[l][n]*k.fac));if(G[g].m[l][n]!=255)G[g].m[l][n]=v;}});
  REG.assign(nreg,vector<uint8_t>(NN,0)); for(auto&r:rp){ if(r.add){raster(r.p,1e-6,[&](int n,double){REG[r.reg][n]=1;}); if(r.grow>0)for(size_t a=0,b=r.p.size()-1;a<r.p.size();b=a++){vector<PT>s={r.p[b],r.p[a]};raster(s,r.grow,[&](int n,double){REG[r.reg][n]=0;});}} else raster(r.p,r.grow,[&](int n,double){REG[r.reg][n]=0;}); }
  for(auto&s:sh)raster(s.p,s.r,[&](int n,double){auto&m=s.qn==1?haloQ[s.l]:haloN[s.l];if(m[n]<200)m[n]++;});
  for(auto&p:pend)for(int l=0;l<NL;l++)if(p.mask>>l&1)raster(p.p,max(p.rad,1e-6),[&](int n,double){Rt&r=R[p.r];int o=own[r.cls*NL+l][n];if(o!=0&&o!=r.net&&r.neck>=0)o=own[r.neck*NL+l][n];if(o==0||o==r.net)r.comp[p.newc].push_back(l*NN+n);});
  ztag.assign(NN,0); for(auto&p:pend){Rt&r=R[p.r];if(r.neck>=0&&!p.big)raster(p.p,p.rad+r.nrad,[&](int n,double){r.zone.push_back(n);});}
  for(auto&r:R){sort(r.zone.begin(),r.zone.end());r.zone.erase(unique(r.zone.begin(),r.zone.end()),r.zone.end());}
  for(auto&r:R)for(size_t k=0;k<r.comp.size();k++)if(r.comp[k].empty())fprintf(stderr,"no start node: %s comp %zu\n",r.name.c_str(),k);
  TT.resize(nc);TTm.resize(nc);TTm2.resize(nc);for(int q=0;q<NV_;q++){T2V[q].resize(nc);T2Vm[q].resize(nc);T2Vm2[q].resize(nc);V2T[q].resize(nc);}
  for(int c=0;c<nc;c++){for(int d=0;d<nc;d++){double r=C[c].w/2+C[d].w/2+max(C[c].clr,C[d].clr);TT[c].push_back(disc(r));TTm[c].push_back(disc(r-.012,.5,.5));TTm2[c].push_back(disc(r-.012,.5,-.5));}
    for(int q=0;q<NV_;q++){double r=C[c].w/2+VR+max(C[c].clr,VC2[q]);T2V[q][c]=disc(r);T2Vm[q][c]=disc(r-.012,.5,.5);T2Vm2[q][c]=disc(r-.012,.5,-.5);V2T[q][c]=disc(r);}}
  for(int q=0;q<NV_;q++)V2V[q]=disc(max(2*VR+VC2[q],2*VDR+HH)); VSELF=disc(2*VDR+HH); NV=disc(1.0); HAL=disc(0.8);
  fprintf(stderr,"ready %.1fs, %zu routables\n",(clock()-t0)/CLOCKS_PER_SEC,R.size());
  vector<int> ord(R.size()); iota(ord.begin(),ord.end(),0); vector<double> key(R.size()); 
  for(size_t k=0;k<R.size();k++){double s=0;auto&r=R[k];double x0=1e9,x1=-1e9,y0=1e9,y1=-1e9;for(auto&c:r.comp)for(int a:c){int n=a%NN;x0=min(x0,(double)(n%NX));x1=max(x1,(double)(n%NX));y0=min(y0,(double)(n/NX));y1=max(y1,(double)(n/NX));}s=(x1-x0)+(y1-y0);key[k]=s*(0.8+0.4*(rng()%1000)/1000.)-(r.qn==1?1e5:0)-(r.plane&&r.comp.size()==1?1e3:0);}
  sort(ord.begin(),ord.end(),[&](int a,int b){return key[a]<key[b];});
  double len=0;size_t nv=0;int bad=0; auto dump=[&](bool say){ ofstream g(av[2]); len=0;nv=0;bad=0; g<<"ROUTES "<<R.size()<<"\n"; g.precision(8);
  for(auto&r:R){commit(r,-1);int c=conflicts(r,false);commit(r,1);if(c||!r.ok){bad++;if(say)fprintf(stderr,"BAD %s ok=%d conflicts=%d\n",r.name.c_str(),(int)r.ok,c);}g<<"R "<<r.name<<" "<<r.net<<" "<<r.cls<<" "<<(r.ok?1:0)<<" "<<c<<" "<<r.path.size()<<" "<<r.vias.size()<<"\n";for(auto&p:r.path){g<<"P "<<p.size();for(int s:p)g<<" "<<s/NN<<" "<<nx((s%NN)%NX)<<" "<<ny((s%NN)/NX)<<" "<<clsAt(r,s/NN,s%NN);g<<"\n";for(size_t k=0;k+1<p.size();k++)if(p[k]/NN==p[k+1]/NN){int d=abs(p[k]%NN-p[k+1]%NN);len+=(d==1||d==NX)?.1:.1414;}}
    if(c){ commit(r,-1); for(auto&p:r.path)for(int s:p){int l=s/NN,n=s%NN;if(occ[clsAt(r,l,n)*NL+l][n])g<<"X "<<l<<" "<<nx(n%NX)<<" "<<ny(n/NX)<<"\n";} for(int v:r.vias)if(occV2[vtOf[r.cls]][v])g<<"X 9 "<<nx(v%NX)<<" "<<ny(v/NX)<<"\n"; commit(r,1);} g<<"V";for(int v:r.vias)g<<" "<<nx(v%NX)<<" "<<ny(v/NX);g<<"\n";nv+=r.vias.size();} };
  double secs=ac>5?atof(av[5]):0; int warm=0; if(ac>6){ ifstream w(av[6]); string ln,nm; map<string,int> ix; for(size_t k=0;k<R.size();k++)ix[R[k].name]=k; int curr=-1; while(getline(w,ln)){ istringstream q(ln); string t2; q>>t2; if(t2=="R"){q>>nm;auto f2=ix.find(nm);curr=f2==ix.end()?-1:f2->second;} else if(t2=="P"&&curr>=0){int n;q>>n;vector<int> p;for(int k=0;k<n;k++){int l,c;double x,y;q>>l>>x>>y>>c;p.push_back(l*NN+(int)lround((y-Y0)/ST-.5)*NX+(int)lround((x-X0)/ST-.5));}R[curr].path.push_back(p);} else if(t2=="V"&&curr>=0){double x,y;while(q>>x>>y)R[curr].vias.push_back((int)lround((y-Y0)/ST-.5)*NX+(int)lround((x-X0)/ST-.5));} }
    for(auto&x:R){x.ok=true;if(!okStatic(x)){ if(getenv("DROPS")){ int bn=-1,bl=-1; bool bv=false; for(auto&p:x.path)for(int q:p){int l=q/NN,n=q%NN;int o=own[clsAt(x,l,n)*NL+l][n];if(o!=0&&o!=x.net){bn=n;bl=l;break;}} if(bn<0)for(int v:x.vias){int o=ownV2[vtOf[x.cls]][v];if(o!=0&&o!=x.net){bn=v;bl=9;bv=true;break;}} (void)bv; if(bn>=0)fprintf(stderr,"DROP %s at layer %d %.2f %.2f owner %d\n",x.name.c_str(),bl,nx(bn%NX),ny(bn/NX),bl==9?ownV2[vtOf[x.cls]][bn]:own[clsAt(x,bl,bn)*NL+bl][bn]); else fprintf(stderr,"DROP %s (%zu paths)\n",x.name.c_str(),x.path.size()); } x.path.clear();x.vias.clear();x.ok=false;}else{commit(x,1);warm++;}} fprintf(stderr,"start solution: %d of %zu routes kept\n",warm,R.size()); }
  vector<char> need(R.size(),1); if(warm)for(size_t k=0;k<R.size();k++)need[k]=!R[k].ok; int best=INT_MAX,still=0; PF=warm?2:0.15; int it; (void)best;(void)still;
  for(it=1;it<=iters;it++){ MARG=100+it*20; it0=it; int nr=0; for(int k:ord)if(need[k]){Rt&r=R[k];if(!r.path.empty())commit(r,-1);route(r);commit(r,1);nr++;}
    int cf=0,cn=0,un=0; for(int k:ord){Rt&r=R[k];commit(r,-1);int c=conflicts(r,true);commit(r,1);need[k]=c>0||!r.ok||(it<4&&!warm);if(c){cf+=c;cn++;}if(!r.ok)un++;}
    // the partners of a conflict move too: every net that touches one is flagged by its own count
    if(it<8||it%5==0||cn==0)fprintf(stderr,"it %d rerouted %d conflicts %d in %d nets, unrouted %d, %.0fs, pf %.2f\n",it,nr,cf,cn,un,(clock()-t0)/CLOCKS_PER_SEC,PF);
    if(it%4==0)dump(false); if(cn==0&&un==0)break; PF=min(PF*1.35,PFMAX); if(it%7==0)shuffle(ord.begin(),ord.end(),rng); }
  auto clearHist=[&](){for(int l=0;l<NL;l++)fill(hist[l].begin(),hist[l].end(),0.f); fill(histV.begin(),histV.end(),0.f);};
  auto clean=[&](int rounds){ HARD=true; HW=1.0; clearHist(); PF=0; for(int k=0;k<rounds;k++){ shuffle(ord.begin(),ord.end(),rng); for(int a:ord){Rt&r=R[a];Rt old=r;double c0=pure(r);commit(r,-1);bool g=route(r);commit(r,1);if(!g||pure(r)>c0+1e-6){commit(r,-1);r.path=old.path;r.vias=old.vias;r.ok=old.ok;commit(r,1);}}} HARD=false; };
  auto total=[&](){double t=0;for(auto&r:R)t+=pure(r);return t;};
  if(it<=iters&&secs>0){ clean(2); MARG=400; vector<double> lb(R.size()); // ideal cost: each net alone among the fixed copper, others ignored
    { HW=1.0; HARD=false; PF=0; clearHist(); for(size_t k=0;k<R.size();k++){Rt t2=R[k]; route(t2); lb[k]=pure(t2);} }
    double T=total(),T0=T,t1=clock(); int tries=0,good=0; fprintf(stderr,"improve: start %.0f, ideal %.0f\n",T,accumulate(lb.begin(),lb.end(),0.0)); vector<double> tabu(R.size(),1);
    while((clock()-t1)/CLOCKS_PER_SEC<secs){ tries++; vector<double> w(R.size()); for(size_t k=0;k<R.size();k++)w[k]=max(0.0,pure(R[k])-lb[k]-1.0)*tabu[k]; discrete_distribution<int> dd(w.begin(),w.end()); int a=dd(rng); tabu[a]*=0.6; for(auto&x:tabu)x=min(1.0,x*1.02);
      vector<vector<vector<int>>> sp(R.size()); vector<vector<int>> sv(R.size()); vector<char> ch(R.size(),0); auto save=[&](int k){if(!ch[k]){ch[k]=1;sp[k]=R[k].path;sv[k]=R[k].vias;}};
      clearHist(); HW=1.1; PF=0.4; save(a); commit(R[a],-1); route(R[a]); commit(R[a],1); bool ok2=false; vector<int> q; int moved=0;
      for(int p=0;p<26;p++){ it0=p+4; q.clear(); for(size_t k=0;k<R.size();k++){Rt&r=R[k]; bool nearby=ch[k]; if(!nearby){ // cheap test first: any other route's copper in the way
              for(auto&pp:r.path){for(int s:pp){int l=s/NN,n=s%NN;if(occ[clsAt(r,l,n)*NL+l][n]>1){nearby=true;break;}}if(nearby)break;} if(!nearby)for(int v:r.vias)if(occV2[vtOf[r.cls]][v]>1){nearby=true;break;} }
            if(!nearby)continue; commit(r,-1); int c=conflicts(r,true); commit(r,1); if(c||!r.ok)q.push_back(k);} if(q.empty()){ok2=true;break;} if(q.size()>40)break; PF=min(max(PF,1.0)*1.5,9.0); shuffle(q.begin(),q.end(),rng); if(p<3){auto z=find(q.begin(),q.end(),a);if(z!=q.end()&&q.size()>1)q.erase(z);} for(int k:q){save(k);commit(R[k],-1);route(R[k]);commit(R[k],1);moved++;} }
      double N2=1e18; if(ok2){ HARD=true;HW=1.0;PF=0;clearHist(); for(int z=0;z<2;z++)for(size_t k=0;k<R.size();k++)if(ch[k]){Rt&r=R[k];Rt old=r;double c0=pure(r);commit(r,-1);bool g=route(r);commit(r,1);if(!g||pure(r)>c0+1e-6){commit(r,-1);r.path=old.path;r.vias=old.vias;r.ok=old.ok;commit(r,1);}} HARD=false; N2=total(); }
      if(N2<T-0.5){good++;T=N2;tabu[a]=1;} else for(size_t k=0;k<R.size();k++)if(ch[k]){commit(R[k],-1);R[k].path=sp[k];R[k].vias=sv[k];R[k].ok=true;commit(R[k],1);} }
    fprintf(stderr,"improve: %d tries, %d kept, %.0f -> %.0f\n",tries,good,T0,T); clean(2); HW=1.0; }
  else if(it<=iters){ // clean-up: every net again with the others as walls
    HARD=true; HW=1.0; BENDX=3; for(int l=0;l<NL;l++)fill(hist[l].begin(),hist[l].end(),0.f); fill(histV.begin(),histV.end(),0.f); PF=0;
    for(int k=0;k<4;k++){ shuffle(ord.begin(),ord.end(),rng); double tot=0;int fail=0; for(int a:ord){Rt&r=R[a];Rt old=r;commit(r,-1);if(!route(r)){r.path=old.path;r.vias=old.vias;r.ok=old.ok;r.cost=old.cost;fail++;}commit(r,1);tot+=r.cost;} fprintf(stderr,"clean-up %d total cost %.0f, kept %d\n",k,tot,fail);} }
  dump(true);
  fprintf(stderr,"done: %d bad, %.0f mm, %zu vias, %.0fs, %ld M nodes\n",bad,len,nv,(clock()-t0)/CLOCKS_PER_SEC,expd/1000000); printf("%d %.0f %zu\n",bad,len,nv); return 0; }
