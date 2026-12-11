// SPDX-License-Identifier: GPL-3.0-only
// One-pass clip for a node-then-way PBF. Keep complete rail ways inside the padded box.
#include <osmium/io/pbf_input.hpp>
#include <osmium/io/pbf_output.hpp>
#include <osmium/visitor.hpp>
#include <osmium/handler.hpp>
#include <unordered_set>
#include <iostream>
#include <string_view>
struct Clip:osmium::handler::Handler{
    osmium::io::Writer& dst;osmium::Box box;std::unordered_set<osmium::object_id_type> points;
    size_t ways=0;
    Clip(osmium::io::Writer& w,osmium::Box b):dst(w),box(b){}
    void node(const osmium::Node& n){if(n.location().valid() && box.contains(n.location())){points.insert(n.id());dst(n);}}
    void way(const osmium::Way& w){auto k=std::string_view(w.tags().get_value_by_key("railway",""));
        if(k!="rail" && k!="narrow_gauge" && k!="light_rail" && k!="tram")return;
        for(auto p:w.nodes())if(!points.count(p.ref()))return;
        dst(w);++ways;
    }
};
int main(int argc,char** argv){
    if(argc!=7)return 2;
    osmium::Box box{osmium::Location{std::stod(argv[3]),std::stod(argv[4])},osmium::Location{std::stod(argv[5]),std::stod(argv[6])}};
    osmium::io::Reader src{argv[1],osmium::osm_entity_bits::node|osmium::osm_entity_bits::way};
    osmium::io::Writer dst{argv[2],osmium::io::overwrite::allow};Clip clip(dst,box);osmium::apply(src,clip);
    dst.close();src.close();std::cout<<clip.points.size()<<" boxed nodes, "<<clip.ways<<" rail ways\n";return clip.ways?0:1;
}
