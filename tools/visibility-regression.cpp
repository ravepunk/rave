// Regression: exercise the production collector and ray tests using local fixtures.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "../roblox-ext/source/framework/roblox/visibility.cpp"
#include "../roblox-ext/source/framework/memory/memory.cpp"

long local_read(HANDLE h, PVOID address, PVOID out, SIZE_T size, PSIZE_T read) {
    return ReadProcessMemory(h, address, out, size, read) ? 0 : -1;
}
extern "C" {
long (*nt_read_virtual_mem)(HANDLE, PVOID, PVOID, SIZE_T, PSIZE_T) = local_read;
long (*nt_write_virtual_mem)(HANDLE, PVOID, PVOID, SIZE_T, PSIZE_T) = nullptr;
}

template<class T> void put(std::vector<unsigned char>& bytes, std::size_t offset, const T& value) {
    assert(offset + sizeof(T) <= bytes.size());
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
}
int main() {
    HANDLE self = nullptr;
    assert(DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &self, 0, FALSE, DUPLICATE_SAME_ACCESS));
    g_memory.handle = self;
    g_memory.base = 1;
    std::vector<unsigned char> model(0x200), workspace(0x500), world(0x400), wall(0x200), decoration(0x200);
    put(model, Offsets::DataModel::Workspace, reinterpret_cast<std::uint64_t>(workspace.data()));
    put(workspace, Offsets::Workspace::World, reinterpret_cast<std::uint64_t>(world.data()));
    game.datamodel = datamodel_t(reinterpret_cast<std::uint64_t>(model.data()));
    const std::array<float,9> identity{1,0,0,0,1,0,0,0,1};
    for (auto* bytes : {&wall, &decoration}) {
        put(*bytes, Offsets::Primitive::Rotation, identity);
        put(*bytes, Offsets::Primitive::Position, vector3{5,0,0});
        put(*bytes, Offsets::Primitive::Size, vector3{2,10,10});
    }
    put(wall, Offsets::Primitive::Flags, std::uint8_t{8});
    const auto wall_address = reinterpret_cast<std::uint64_t>(wall.data());
    std::vector<std::uint64_t> pointers{wall_address, reinterpret_cast<std::uint64_t>(decoration.data()), wall_address};
    const auto begin = reinterpret_cast<std::uint64_t>(pointers.data());
    primitive_range_t range{begin, begin + pointers.size()*8, begin + pointers.size()*8};
    put(world, Offsets::World::Primitives, range);
    std::vector<visibility::box_t> boxes;
    collect_boxes(boxes);
    assert(boxes.size() == 1 && boxes[0].primitive == wall_address);
    g_boxes = boxes;
    g_box_count.store(boxes.size());
    assert(!visibility::is_visible({0,0,0}, {10,0,0}));
    assert(visibility::is_visible({0,0,0}, {0,0,20}));
    assert(visibility::is_visible({0,0,0}, {10,0,0}, {wall_address}));
    range.end = begin - 8;
    put(world, Offsets::World::Primitives, range);
    collect_boxes(boxes);
    assert(boxes.empty() && g_stage.load() == stage_t::invalid_range);
    range = {begin, begin+1, begin+8};
    put(world, Offsets::World::Primitives, range);
    collect_boxes(boxes);
    assert(boxes.empty() && g_stage.load() == stage_t::invalid_range);
    range = {begin, begin, begin + (maximum_primitives+1)*8};
    put(world, Offsets::World::Primitives, range);
    collect_boxes(boxes);
    assert(boxes.empty() && g_stage.load() == stage_t::invalid_range);
    range = {};
    put(world, Offsets::World::Primitives, range);
    collect_boxes(boxes);
    assert(boxes.empty() && g_stage.load() == stage_t::collected);
    g_boxes.clear(); g_box_count.store(0);
    assert(!visibility::is_visible({0,0,0}, {10,0,0}));
    std::puts("PASS: vector collection, collision filter, deduplication, blocked/clear/ignored rays, malformed/oversized/empty ranges");
}
