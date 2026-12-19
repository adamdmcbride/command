// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
//
// Writing a value over one of the same kind in a row that is kept from snapshot to
// snapshot: where it is, instead of making a Variant for it, which costs more.
#pragma once

#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/variant_internal.hpp>
#include <godot_cpp/variant/vector3.hpp>

namespace barsim_godot {

template <class T, godot::Variant::Type TYPE>
inline void write_over(godot::Dictionary& row, const godot::Variant& key, const T& to) {
	godot::Variant& held = row[key];
	if (held.get_type() == TYPE) *godot::VariantInternal::get_internal_value<T>(&held) = to;
	else held = to;
}
inline void write_float(godot::Dictionary& row, const godot::Variant& key, double to) { write_over<double, godot::Variant::FLOAT>(row, key, to); }
inline void write_int(godot::Dictionary& row, const godot::Variant& key, int64_t to) { write_over<int64_t, godot::Variant::INT>(row, key, to); }
inline void write_vector(godot::Dictionary& row, const godot::Variant& key, const godot::Vector3& to) { write_over<godot::Vector3, godot::Variant::VECTOR3>(row, key, to); }

// the same where the value's place is known
inline void put_float(godot::Variant* held, double to) {
	if (held->get_type() == godot::Variant::FLOAT) *godot::VariantInternal::get_internal_value<double>(held) = to;
	else *held = to;
}
inline void put_vector(godot::Variant* held, const godot::Vector3& to) {
	if (held->get_type() == godot::Variant::VECTOR3) *godot::VariantInternal::get_internal_value<godot::Vector3>(held) = to;
	else *held = to;
}
inline void put_int(godot::Variant* held, int64_t to) {
	if (held->get_type() == godot::Variant::INT) *godot::VariantInternal::get_internal_value<int64_t>(held) = to;
	else *held = to;
}

}  // namespace barsim_godot
