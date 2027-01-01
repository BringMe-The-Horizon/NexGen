#pragma once

// Read the same authoritative accumulator as ReadValue(MapData). Keep every
// positive mineral cell in its original order; no deltas, age cache or engine
// state mutation. Static terrain is still requested separately at initialization.
namespace ore_snapshot {
template<class Output, class Input>
void copy_positive(Output* dst, const Input& src) {
    dst->Clear();
    dst->set_width(src.width());
    dst->set_height(src.height());
    dst->set_offset_x(src.offset_x());
    dst->set_offset_y(src.offset_y());
    for (const auto& cell : src.cells()) {
        if (cell.tiberium_value() <= 0) continue;
        auto* out = dst->add_cells();
        out->set_index(cell.index());
        out->set_tiberium_value(cell.tiberium_value());
    }
}
}
