// SPDX-License-Identifier: GPL-3.0-only
// Build one profile per physical shape, including shapes from publishers.
// Usage in the unpacked table directory: geometry edges.bin speeds.rsp ground.sgr
#include "context_io.hpp"
#include <climits>
#include <cstring>

namespace {
using namespace ridebook::context;
struct Axis {int32_t x,y,z,u,v,h;unsigned cover;};
struct Ground {char magic[4];int32_t x,y;unsigned w,h;};
struct Levels {
    File<Axis> axes{"axes"};
    File<int16_t> ground;
    Grid grid;
    Ground header;
    explicit Levels(const char* path):ground(path,sizeof(Ground)){
        std::memcpy(&header,ground.mem,sizeof(header));
        check(!std::memcmp(header.magic,"SGR1",4) && size_t(header.w)*header.h==ground.n,"ground grid");
        for(unsigned i=0;i<axes.n;++i){
            auto a=axes[i];grid.add(chart(a.x,a.y),chart(a.u,a.v),i);
        }
    }
    int surveyed(Vec p,Vec d,unsigned cover)const{
        double best=18*18,lo=INFINITY,hi=-INFINITY,z=0;
        grid.near(p,18,[&](unsigned i){
            auto a=axes[i];if(a.cover!=cover)return;
            Vec start=chart(a.x,a.y),delta=chart(a.u,a.v)-start;
            double n=delta.square(),dot=d.dot(delta);
            if(n<.0001 || dot*dot<.81*n || std::abs(a.h-a.z)>50*std::sqrt(n)+200)return;
            double t=std::clamp((p-start).dot(delta)/n,0.,1.);
            double err=(start+delta*t-p).square();if(err>18*18)return;
            double v=(a.z+t*(a.h-a.z))*.01;
            lo=std::min(lo,v);hi=std::max(hi,v);
            if(err<=best){best=err;z=v;}
        });
        return lo<=hi && hi-lo<=8?int(std::lround(z)):INT16_MIN;
    }
    // A ground surface is a weaker source than a railway survey. Reject
    // steep slopes, missing cells, bridges and covered alignments.
    int surface(Vec p)const{
        double x=p.x/96-header.x,y=p.y/96-header.y;
        if(x<0 || y<0 || x+1>=header.w || y+1>=header.h)return INT16_MIN;
        unsigned i=unsigned(x),j=unsigned(y);x-=i;y-=j;
        auto at=ground.data+size_t(j)*header.w+i;
        int a=at[0],b=at[1],c=at[header.w],d=at[header.w+1];
        int low=std::min({a,b,c,d});
        if(low==INT16_MIN || std::max({a,b,c,d})-low>8)return INT16_MIN;
        int z=std::lround(4*((a+x*(b-a))*(1-y)+(c+x*(d-c))*y));
        return z>=-500 && z<=7000?z:INT16_MIN;
    }
};

// Exclude second tracks, including separate bores. Only a strictly
// positive longitudinal overlap counts. Adjacent edges share an end.
bool single(const Board& g,unsigned k){
    auto e=g.e[k];if((e.kind&7)>1 || (e.kind&32))return false;
    auto a=xy(e.u),b=xy(e.v),u=b-a;double n=u.square();
    if(n<.01)return false;
    bool ok=true;
    g.grid.near((a+b)*.5,int(1101+.5*std::sqrt(n)),[&](unsigned j){
        if(!ok || k==j)return;
        auto other=g.e[j];
        auto c=xy(other.u)-a,v=xy(other.v)-xy(other.u);
        double dot=u.dot(v);
        if(!dot || dot*dot<.64*n*v.square())return;
        double t=-u.dot(c)/dot,r=t+n/dot;
        if(t>r)std::swap(t,r);
        t=std::max(t,0.);r=std::min(r,1.);
        if(r-t<=1e-8)return;
        double left=u.normal().dot(c+v*t),right=u.normal().dot(c+v*r);
        if(left*right<=0 || std::min(left*left,right*right)<=1100.*1100*n)ok=false;
    });
    return ok;
}
std::vector<int> blocks(const Board& g){
    std::vector<int> mark(g.e.n);
    for(unsigned i=0;i<g.e.n;++i)if(single(g,i))mark[i]=INT_MAX;
    unsigned next=0;
    for(unsigned i=0;i<g.e.n;++i)if(mark[i]==INT_MAX){
        // Grow both ways to the next junction, turnout or parallel track.
        std::vector<unsigned> part;double length=0;
        for(unsigned side=0;side<2;++side){
            unsigned a=i*2+side;
            while(true){
                if(mark[a/2]==INT_MAX){
                    mark[a/2]=0;part.push_back(a^side);
                    auto e=g.e[a/2];length+=distance(e.u,e.v);
                }
                auto& node=g.node(a^1);if(node.degree!=2)break;
                a=node.start==(a^1)?g.arcs[node.start].next:node.start;
                if(mark[a/2]!=INT_MAX)break;
            }
        }
        if(length>=500){
            ++next;
            for(auto a:part)mark[a/2]=a&1?-int(next):int(next);
        }
    }
    std::cerr<<next<<" candidate single-track blocks\n";
    return mark;
}
struct Match {uint16_t speed=0;uint8_t kind=0,bridge=0;int block=0;};
struct Model {
    const Board& g;
    File<Speeds> speeds;
    std::vector<int> id;
    Model(const Board& graph,const char* path):g(graph),speeds(path,36),id(blocks(g)){
        check(speeds.n==g.e.n,"speed count");
    }
    Match match(Vec p,Vec u)const{
        double best=30*30;unsigned index=None;bool backwards=false;
        g.grid.near(p,30,[&](unsigned j){
            auto e=g.e[j];if(e.kind&32)return;
            Vec a=xy(e.u),v=xy(e.v)-a;
            double dot=u.dot(v),n=v.square();
            if(n<.01 || dot*dot<.72*n)return;
            double t=std::clamp((p-a).dot(v)/n,0.,1.);
            double score=(p-a-v*t).square()+400*(1-dot*dot/n);
            if(score<best){best=score;index=j;backwards=dot<0;}
        });
        if(index==None)return {};
        auto e=g.e[index];auto v=speeds[index];
        return {backwards?v.backward:v.forward,uint8_t(e.kind&8?2:1),uint8_t(e.kind&16),
                backwards?-id[index]:id[index]};
    }
};

struct SectionIndex {uint32_t length,height,first,n;};
struct Block {unsigned lo,hi;int id;};
void generate(const Tables& t,const Model& model,const Levels& levels){
    Sink<SectionIndex> meta("profile");
    Sink<int16_t> heights("elevations");
    Sink<Limit> cover("cover");
    Sink<Range> keys("links");
    Sink<Block> stretches("blocks");
    File<Limit> limits("limits");File<Range> ranges("ranges");
    uint64_t measured=0,estimated=0,known=0,published=0,bores=0;
    for(unsigned j=0;j<t.shapes.n;++j){
        auto s=t.shapes[j];auto path=t.arc(j);
        SectionIndex index{s.length,heights.count,cover.count,0};
        std::vector<Limit> segments;
        std::vector<Block> spans;
        auto record=[&](unsigned end,Match m){
            if(segments.empty() || segments.back().kmh!=m.speed || segments.back().cover!=m.kind)
                segments.push_back({end,m.speed,m.kind,0});
            else segments.back().end=end;
        };
        bool source=j<t.original;
        unsigned ri=0;Range range=source?Range{}:ranges[j-t.original];
        check(s.length && s.length==path.v[s.n-1].cm && !path.v[0].cm,"curve extent");
        // Sample at 64 m and at the two endpoints. Height uses every
        // second sample. The router's exact original limits stay intact.
        for(unsigned cm=0;;cm=std::min(s.length,cm+6400)){
            auto p=path.at(cm);
            Vec u=(path.at(std::min(s.length,cm+1500))-path.at(cm>1500?cm-1500:0)).unit();
            Match m=model.match(p,u);
            if(!source){
                while(ri+1<range.n && limits[range.first+ri].end<=cm)++ri;
                auto info=limits[range.first+ri];
                if(m.kind!=info.cover)m.block=0;
                m.kind=info.cover;
            }else{
                auto end=std::min(s.length,cm+3200);
                if(cm==0 || segments.back().end<end)record(end,m);
                ++published;known+=m.kind!=0;bores+=m.kind==2;
            }
            if(cm%12800==0 || cm==s.length){
                int z=m.kind?levels.surveyed(p,u,m.kind):INT16_MIN;
                if(z!=INT16_MIN)++measured;
                else if(m.kind==1 && !m.bridge && u.square()>.9){
                    z=levels.surface(p);
                    if(z!=INT16_MIN)++estimated;
                }
                heights.put(int16_t(z));
            }
            if(m.block){
                unsigned lo=cm>3200?cm-3200:0,hi=std::min(s.length,cm+3200);
                if(!spans.empty() && spans.back().id==m.block && spans.back().hi>=lo)spans.back().hi=hi;
                else spans.push_back({lo,hi,m.block});
            }
            if(cm==s.length)break;
        }
        for(auto seg:segments)cover.put(seg);
        index.n=cover.count-index.first;meta.put(index);
        auto start=stretches.count;
        for(auto span:spans)if(span.hi-span.lo>=50000)stretches.put(span);
        keys.put({start,stretches.count-start});
        if(j%25000==0)std::cerr<<"profile "<<j<<"/"<<t.shapes.n<<'\n';
    }
    std::cout<<"{\"shapes\":"<<meta.count<<",\"samples\":"<<heights.count<<",\"surveyed\":"<<measured
        <<",\"terrain\":"<<estimated<<",\"publisher_points\":"<<published<<",\"matched\":"<<known
        <<",\"covered\":"<<bores<<",\"spans\":"<<cover.count<<",\"single\":"<<stretches.count<<"}\n";
}
}
int main(int argc,char** argv){
    try{
        check(argc>=4,"geometry edges.bin speeds.rsp ground.sgr [additional-table-dir ...]");
        Board graph(argv[1]);Levels levels(argv[3]);Model model(graph,argv[2]);
        auto home=std::filesystem::current_path();
        generate(Tables{},model,levels);
        for(int i=4;i<argc;++i){
            std::filesystem::current_path(home/argv[i]);
            generate(Tables{},model,levels);
        }
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
