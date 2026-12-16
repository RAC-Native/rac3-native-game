// ties whose packets look the same to the run-time matcher (same class, same list/regs/skeleton) but name other textures
#include <formats/world_mrp.h>
#include <cstdio>
#include <map>
#include <string>
using namespace rac3::mrpw;
int main(int,char**v){ World w; if(!read_world(v[1],w)) return 1; size_t same=0,bad=0,cross=0,crossbad=0;
 struct E{const TieClass*c;const TiePacket*p;}; std::map<std::string,std::vector<E>> m;
 for(auto&c:w.ties) for(auto&p:c.packets) for(auto&d:p.draws){ std::string k; auto a=[&](const void*q,size_t n){k.append((const char*)q,n);};
  for(auto r:d.regs)a(&r,4); a(&d.l0,4);a(&d.n,4);a(&d.starts,1); for(size_t q=0;q<d.list.size()/16;++q) a(&d.list[16*q+12],4); for(auto&s:d.skel){a(&s.off,2);a(&s.w[2],8);} m[k].push_back({&c,&p}); }
 auto tex=[](const E&e){std::string s; for(int i:e.p->prims) s+=std::to_string(i<(int)e.c->textures.size()?e.c->textures[i].texture:-9)+","; return s;};
 for(auto&[k,l]:m) for(size_t i=0;i<l.size();++i)for(size_t j=i+1;j<l.size();++j){ bool df=tex(l[i])!=tex(l[j]); if(l[i].c==l[j].c){++same; if(df){++bad; if(bad<=25)printf("class %u lod %d/%d packet %d/%d tex %s | %s\n",l[i].c->index,l[i].p->lod,l[j].p->lod,l[i].p->index_in_lod,l[j].p->index_in_lod,tex(l[i]).c_str(),tex(l[j]).c_str());}} else {++cross; crossbad+=df;} }
 printf("same class pairs %zu, other textures %zu; cross class %zu, other textures %zu\n",same,bad,cross,crossbad); }
