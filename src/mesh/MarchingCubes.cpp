#include "pcg/BiomeType.hpp"
#include "pcg/CaveGenerator.hpp"
#include <optional>
#include "pcg/TerrainGenerator.hpp"
#include "mesh/MarchingCubes.hpp"
#include "pcg/StructureGenerator.hpp"
namespace sos {
void triangle(Mesh &mesh, Vec3 a, Vec3 b, Vec3 c, Vec3 color, Vec3 outward) {
    Vec3 n = cross(b - a, c - a);
    if (dot(n, n) < 1e-18) {
        return;
    }
    if (dot(n, outward) < 0) {
        std::swap(b, c);
        n = n * (-1.0f);
    }
    n = unit(n);
    for (auto p : {a, b, c}) {
        mesh.push_back({float(p.x), float(p.y), float(p.z), float(n.x), float(n.y), float(n.z),
                        float(color.x), float(color.y), float(color.z)});
    }
}
Mesh MarchingCubes::extract(const Chunk &c, const Seeds &seeds) {
    Mesh result;
    extractInto(result, c, seeds);
    return result;
}
void MarchingCubes::extractInto(Mesh &mesh, const Chunk &c, const Seeds &seeds) {
    mesh.clear();
    mesh.reserve(9000);
    StructureGenerator roads(seeds);
    auto base = origin(c.coord);
    TerrainGenerator terrain(seeds);
    const Seed caveSeed=SeedRouter::derive(seeds,Algorithm::Caves);
    // At a shared face, evaluate both sides of the slope using the same base epoch.
    // This keeps normals independent of which neighboring chunks are currently resident.
    std::vector<Vec3> gradients(c.field.size());
    std::vector<bool> ready(c.field.size());
    struct Column {double height, protect; Vec3 profile;};
    std::array<std::optional<Column>,(Width+2)*(Width+2)> columns{};
    auto boundarySample=[&](int x,int y,int z) {
        double wx=base.x+x*Step, wz=base.z+z*Step;
        auto &column=columns[(z+1)*(Width+2)+x+1];
        if (!column) {
            auto profile=CaveGenerator::tunnelProfile(caveSeed,wx,wz);
            double protect=std::max(1-smooth(1.5,3.5,roads.roadDistance(wx,wz)),
                                1-smooth(4,8,std::hypot(wx,wz)));
            column=Column{terrain.heightAt(wx,wz),protect,profile};
        }
        return CaveGenerator::density(caveSeed,{wx,double(Bottom+y*Step),wz},
                                      column->height,column->profile.x,column->profile.y,3.3,column->protect);
    };
    auto gradient=[&](int x,int y,int z) {
        auto i=Chunk::sampleIndex(x,y,z);
        if(!ready[i]) {
            int lo=std::max(y-1,0), hi=std::min(y+1,Levels);
            gradients[i]={
                x==0 || x==Cells ? boundarySample(x+1,y,z)-boundarySample(x-1,y,z)
                                 : c.sample(x+1,y,z)-c.sample(x-1,y,z),
                2.*(c.sample(x,hi,z)-c.sample(x,lo,z))/(hi-lo),
                z==0 || z==Cells ? boundarySample(x,y,z+1)-boundarySample(x,y,z-1)
                                 : c.sample(x,y,z+1)-c.sample(x,y,z-1)};
            ready[i]=true;
        }
        return gradients[i];
    };
    constexpr int tetra[][4] = {{0, 1, 3, 7}, {0, 1, 5, 7}, {0, 2, 3, 7},
                                {0, 2, 6, 7}, {0, 4, 5, 7}, {0, 4, 6, 7}};
    for (int z = 0; z < Cells; ++z) {
        for (int x = 0; x < Cells; ++x) {
            Climate weights{};
            for (int i = 0; i < 4; ++i) {
                for (int dz : {0, 1}) {
                    for (int dx : {0, 1}) {
                        weights[i] += .25f * c.climate[(z + dz) * Width + x + dx][i];
                    }
                }
            }
            double road =
                1 -
                smooth(.8, 2., roads.roadDistance(base.x + x * Step + 1, base.z + z * Step + 1));
            for (int y = 0; y < Levels; ++y) {
                std::array<double, 8> f;
                unsigned mask = 0;
                for (int v = 0; v < 8; ++v) {
                    f[v] = c.sample(x + (v & 1), y + ((v >> 1) & 1), z + (v >> 2));
                    if (f[v] < 0) {
                        mask |= 1u << v;
                    }
                }
                if (mask == 0 || mask == 255) {
                    continue;
                }
                std::array<Vec3, 8> p;
                for (int v = 0; v < 8; ++v) {
                    p[v] = {double((x + (v & 1)) * Step),
                            double(Bottom + (y + ((v >> 1) & 1)) * Step),
                            double((z + (v >> 2)) * Step)};
                }
                std::array<Vec3,8> normals;
                for(int v=0;v<8;++v)
                    normals[v]=gradient(x+(v&1),y+((v>>1)&1),z+(v>>2));
                auto cut = [&](int a, int b) {
                    // Always interpolate in positive lattice-index order, including on shared
                    // faces.
                    if (a > b) {
                        std::swap(a, b);
                    }
                    return p[a] + (p[b] - p[a]) * float(f[a] / (f[a] - f[b]));
                };
                auto emit = [&](Vec3 a, Vec3 b, Vec3 d, Vec3 air) {
                    Vec3 n = unit(cross(b - a, d - a));
                    if (dot(n, air) < 0) {
                        n = n * (-1.0f);
                    }
                    double snow = smooth(12.0, 27.0, double(a.y + b.y + d.y) / 3.0) *
                                  smooth(0.3, 0.9, double(n.y));
                    Vec3 color{};
                    for (unsigned i = 0; i < weights.size(); ++i) {
                        color += biomeTypes()[i].surface(snow) * float(weights[i]);
                    }
                    float cliff = float(0.45 * (1.0 - smooth(0.35, 0.8, double(n.y))));
                    color = color * (1.f - cliff) + Vec3{.32f, .34f, .32f} * cliff;
                    float track = float(road * smooth(0.5, 0.85, double(n.y)));
                    color = color * (1.f - track) + Vec3{.6f, .49f, .33f} * track;
                    const auto first=mesh.size();
                    triangle(mesh, a, b, d, color, air);
                    for(auto i=first;i<mesh.size();++i) {
                        auto &v=mesh[i];
                        Vec3 uv=(Vec3{v.x,v.y,v.z}-p[0])*float(1.0/Step), g{};
                        for(int k=0;k<8;++k) {
                            float w=(k&1 ? uv.x : 1.f-uv.x)*(k&2 ? uv.y : 1.f-uv.y)*(k&4 ? uv.z : 1.f-uv.z);
                            g+=normals[k]*w;
                        }
                        g=unit(g,n);
                        v.nx=g.x;v.ny=g.y;v.nz=g.z;
                    }
                };
                for (auto &t : tetra) {
                    int solid[4], air[4], ns = 0, na = 0;
                    for (int v : t) {
                        if (f[v] < 0) {
                            solid[ns++] = v;
                        } else {
                            air[na++] = v;
                        }
                    }
                    if (!ns || !na) {
                        continue;
                    }
                    Vec3 outward = p[air[0]] - p[solid[0]];
                    if (ns == 2) {
                        auto a = cut(solid[0], air[0]), b = cut(solid[0], air[1]),
                             d = cut(solid[1], air[0]), e = cut(solid[1], air[1]);
                        emit(a, b, d, outward);
                        emit(b, e, d, outward);
                    } else {
                        int lone = ns == 1 ? solid[0] : air[0];
                        int *other = ns == 1 ? air : solid;
                        emit(cut(lone, other[0]), cut(lone, other[1]), cut(lone, other[2]),
                             outward);
                    }
                }
            }
        }
    }
}
} // namespace sos
