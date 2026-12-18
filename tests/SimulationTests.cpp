#include "core/FixedClock.hpp"
#include "input/MovementKeys.hpp"
#include "player/FirstPersonController.hpp"
#include "world/ChunkStreamer.hpp"
#include <chrono>
#include <iostream>
#include <thread>

using namespace sos;
using Scan = sf::Keyboard::Scan;
namespace {
void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}
bool finite(Vec3 p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

/// Drives production commands, streaming, state transitions and both update rates without a window.
struct Run final : CommandReceiver {
    WorldState world;
    TemporalEngine time;
    PhysicsEngine physics{world};
    ChunkStreamer streamer{world, time, 1, 2};
    FirstPersonController player{physics, world};
    FixedClock clock;
    MovementKeys keys;
    unsigned loads = 0, unloads = 0;
    Subscription loaded = world.loaded.observe([this](const OnChunkLoaded &) { ++loads; });
    Subscription unloaded = world.unloaded.observe([this](const OnChunkUnloaded &) { ++unloads; });
    void move(Movement m) override { player.move(m); }
    void look(double x, double y) override { player.camera.look(x,y); }
    void jump() override { player.jump(); }
    void toggleFly() override { player.toggleFly(); }
    void cycleEpoch() override { time.next(); }
    void toggleWire() override {}
    void applySeeds(Seeds seeds) override {
        world.regenerate(seeds);
        require(world.residents().empty() && physics.bodies().empty(), "Reset retained live state");
        player.camera.position = {};
        clock.reset();
    }
    void regenerateSeeds() override {
        auto seeds = world.router.seeds();
        seeds.randomize();
        applySeeds(seeds);
    }
    void spawnBody() override {
        RigidBody box;
        box.shape = Shape::Box;
        box.position = player.camera.position + player.camera.forward() * 2.0f;
        box.velocity = player.camera.forward() * 7.0f;
        require(physics.spawn(box), "Spawn in resident tile failed");
    }
    void stream() {
        streamer.setFocus(player.camera.position);
        require(streamer.update(1./60) <= 2, "Publication budget exceeded");
        require(world.residents().size() <= 25, "Resident bound exceeded");
    }
    void settle() {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        Coord center = locate(player.camera.position.x, player.camera.position.z);
        for (;;) {
            stream();
            bool ready = true;
            for (int z=-1; z<=1; ++z) for (int x=-1; x<=1; ++x) {
                auto c = world.find({center.x+x, center.z+z});
                ready &= c && c->epoch == time.epoch();
            }
            if (ready) break;
            require(std::chrono::steady_clock::now()<deadline, "Streaming deadline exceeded");
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    }
    void frame(double dt=FixedClock::step) {
        MoveCommand(keys.sample()).execute(*this);
        player.update(dt);
        stream();
        physics.update(dt);
        clock.advance(dt,[&](double step) {
            player.fixedUpdate(step);
            physics.fixedUpdate(step);
            player.afterPhysics();
        });
        require(finite(player.camera.position) && finite(player.camera.forward()), "Invalid camera");
        for (auto &b: physics.bodies())
            require(finite(b.position) && finite(b.velocity), "Invalid body");
    }
    void home() {
        keys.clear();
        player.spawn();
        for (int i=0;i<50;++i) frame();
        require(player.body().grounded,"Spawn failed to ground");
    }
    double travel(sf::Keyboard::Scancode key, bool fly, bool sprint, double pitch, Vec3 axis) {
        home();
        player.camera.yaw = .6;
        player.camera.pitch = 0;
        LookCommand(0,pitch).execute(*this);
        if (fly) ToggleFlyCommand{}.execute(*this);
        auto start = player.camera.position;
        keys.set(key,true);
        keys.set(Scan::RShift,sprint);
        for (int i=0;i<15;++i) frame();
        return dot(player.camera.position-start,axis);
    }
    void movement() {
        const Vec3 forward{std::sin(.6),0,-std::cos(.6)}, right{std::cos(.6),0,std::sin(.6)};
        for (bool fly: {false,true}) {
            for (double pitch: {-2000.,2000.}) {
                for (auto [key,axis]: {std::pair{Scan::W,forward},{Scan::Up,forward},
                    {Scan::S,forward*(-1.0f)},{Scan::Down,forward*(-1.0f)},{Scan::A,right*(-1.0f)},
                    {Scan::Left,right*(-1.0f)},{Scan::D,right},{Scan::Right,right}})
                    require(travel(key,fly,false,pitch,axis) > .02,"Held key failed directional displacement");
            }
            auto walk = travel(Scan::W,fly,false,0,forward);
            require(travel(Scan::W,fly,true,0,forward)>1.4*walk,"Sprint failed to increase speed");
        }
        home();
        JumpCommand{}.execute(*this);
        frame();
        require(player.body().velocity.y>3,"Jump impulse missing");
        for (int i=0;i<420;++i) {
            keys.set(Scan::W,i%60<30);
            keys.set(Scan::LShift,i%80<40);
            LookCommand(16.,(i/40)%2?55.:-55.).execute(*this);
            frame(i%2 ? .024 : .009);
        }
    }
    void seams(Coord c) {
        auto &a=*world.find(c);
        for (bool east:{false,true}) {
            auto &b=*world.find({c.x+east,c.z+!east});
            for(int t=0;t<Width;++t) {
                int ax=east?Cells:t,az=east?t:Cells,bx=east?0:t,bz=east?t:0;
                require(a.heights[az*Width+ax]==b.heights[bz*Width+bx] &&
                    a.climate[az*Width+ax]==b.climate[bz*Width+bx],"Height or climate seam");
                for(int y=0;y<=Levels;++y)
                    require(a.sample(ax,y,az)==b.sample(bx,y,bz),"Cave seam");
            }
        }
    }
    void crossing() {
        home();
        ToggleFlyCommand{}.execute(*this);
        player.camera.yaw=pi/2; player.camera.pitch=0;
        keys.set(Scan::LShift,true);
        for(int target:{12,-12}) {
            keys.set(Scan::W,target>0);keys.set(Scan::S,target<0);
            Coord prev=locate(player.camera.position.x,player.camera.position.z);
            for(int n=0;prev.x!=target;++n) {
                require(n<3000,"Failed to reach target chunk");
                frame();
                auto next=locate(player.camera.position.x,player.camera.position.z);
                if(next!=prev) {settle();seams(next);prev=next;}
            }
        }
        require(loads>36 && unloads>36 && !world.find({12,0}),"Distant chunks stayed resident");
    }
    void chaos() {
        for(int cycle=0;cycle<4;++cycle) {
            RegenerateSeedsCommand{}.execute(*this);
            stream(); // Change epoch and seed with asynchronous work outstanding.
            CycleEpochCommand{}.execute(*this);
            RegenerateSeedsCommand{}.execute(*this);
            settle();home();
            for(int b=0;b<140;++b) {
                LookCommand(45.,0).execute(*this);
                SpawnBodyCommand{}.execute(*this);
            }
            require(physics.bodies().size()==129,"Dynamic pool bound");
            for(int i=0;i<6;++i) {
                ToggleFlyCommand{}.execute(*this);
                CycleEpochCommand{}.execute(*this);
                frame();
            }
            settle();
        }
    }
};
void guards() {
    EventQueue q;
    for(std::size_t i=0;i<EventQueue::Capacity;++i) q.post([]{});
    try {q.post([]{});throw std::runtime_error("Missing queue bound");} catch(const std::length_error&) {}
    struct Repost {
        EventQueue &queue;
        ~Repost() { queue.post([] {}); }
    };
    q.clear();
    auto owner = std::shared_ptr<Repost>(new Repost{q});
    q.post([owner] {});
    owner.reset();
    q.clear();
    require(q.size()==1, "Discarded capture did not re-enter queue");
    Chunk c;
    try {c.sample(-1,1,1);throw std::runtime_error("Missing axis check");} catch(const std::out_of_range&) {}
    try {locate(INFINITY,0);throw std::runtime_error("Missing coordinate check");} catch(const std::out_of_range&) {}
    WorldState w;
    bool guarded=false;
    auto subscription=w.loaded.observe([&](const OnChunkLoaded &e){
        try {w.evict(e.chunk.coord);} catch(const std::logic_error&) {guarded=true;}
    });
    w.publish(c);
    require(guarded && w.find({0,0}),"Observer recycled borrowed storage");
    c.field.clear();
    try {w.publish(c);throw std::runtime_error("Accepted incomplete tile");} catch(const std::invalid_argument&) {}
}
}
int main() {
    try {
        guards();
        for(unsigned i=0;i<3;++i) {
            Run run;
            Seeds seeds;
            seeds.world+=i;
            run.applySeeds(seeds);run.settle();run.movement();run.crossing();run.chaos();
            std::cout<<"PASS run "<<i+1<<": WASD/arrows, sprint, jump, pitch extremes, +12/-12 chunks, seams, R/T/F, 560 box spawns\n";
        }
        std::cout<<"PASS queue/pool bounds, borrowed chunks, lattice and coordinate guards\n";
    } catch(const std::exception &e) {std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
