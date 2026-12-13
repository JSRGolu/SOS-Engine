#include "pcg/CaveGenerator.hpp"
#include "pcg/Noise.hpp"
namespace sos {
Vec3 CaveGenerator::tunnelProfile(Seed seed,double x,double z) {
    const double phase=double(seed%1024)*.03;
    return {std::remainder(z-10*std::sin(x*.065+phase)-6*std::sin(x*.13+phase),36.),
            5+4*std::sin(x*.08+phase)+2*std::sin(z*.12),0};
}
double CaveGenerator::density(Seed seed,Vec3 p,double height,double side,double level,double radius,double protect) {
    double ground=p.y-height;
    double tunnel=radius-std::hypot(side,(p.y-level)*.92);
    if(std::abs(side)<7 && std::abs(p.y-level)<7)
        tunnel+=.65*noise(seed,p.x*.21,p.y*.2,p.z*.21);
    return std::lerp(std::max(ground,tunnel),ground,protect);
}
void CaveGenerator::carve(Chunk &c, const Seeds &seeds, const StructureGenerator &structures) {
    auto base = origin(c.coord);
    Seed seed = SeedRouter::derive(seeds, Algorithm::Caves);
    Random local(SeedRouter::derive(seeds, Algorithm::Caves, 1, c.coord.x, c.coord.z, c.epoch > 0));
    double growth = c.epoch ? 1 + local.next() : 0;
    for (int z = 0; z < Width; ++z) {
        for (int x = 0; x < Width; ++x) {
            double lx = x * Step, lz = z * Step, wx = base.x + lx, wz = base.z + lz;
            auto profile=tunnelProfile(seed,wx,wz);
            double edge = std::min({lx, lz, Side - lx, Side - lz});
            double radius = 3.3 + growth * smooth(0, 6, edge);
            double protect = 1 - smooth(1.5, 3.5, structures.roadDistance(wx, wz));
            protect = std::max(protect, 1 - smooth(4, 8, std::hypot(wx, wz)));
            for (const auto &box : c.structures) {
                double gap = std::max(std::abs(lx - box.center.x) - box.half.x,
                                      std::abs(lz - box.center.z) - box.half.z);
                protect = std::max(protect, 1 - smooth(1, 3, gap));
            }
            for (int y = 0; y <= Levels; ++y) {
                c.sample(x,y,z)=float(density(seed,{wx,double(Bottom+y*Step),wz},c.heights[z*Width+x],
                                              profile.x,profile.y,radius,protect));
            }
        }
    }
}
} // namespace sos
