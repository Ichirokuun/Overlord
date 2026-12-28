#pragma once
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

// The game keeps one bit per scene object and lamp ("primary light" after the
// sun). A lamp's shadow map draws only objects whose bit is set.
namespace vr::gameplay::lamp_shadow
{
	inline constexpr unsigned scene_objects = 4032; // R_InitGraphicsGlobals entCount.
	inline constexpr unsigned maximum_lamps = 4096;

	struct lamp { std::array<float, 3> origin{}; float radius{}; };

	// All lamps of object 0, then all lamps of object 1, and so on.
	constexpr std::size_t bit_index(unsigned object, unsigned lamp_number, unsigned lamps) noexcept
	{
		return static_cast<std::size_t>(object) * lamps + lamp_number;
	}
	constexpr std::size_t table_words(unsigned lamps) noexcept
	{
		return (static_cast<std::size_t>(scene_objects) * lamps + 31) / 32;
	}

	inline bool reaches(const lamp& l, const std::array<float, 3>& at, float radius) noexcept
	{
		float distance{};
		for (std::size_t i = 0; i < 3; ++i) distance += (at[i] - l.origin[i]) * (at[i] - l.origin[i]);
		const float range = l.radius + radius;
		return std::isfinite(distance) && range > 0 && distance < range * range;
	}

	// Other bits in a word belong to native objects: change ours atomically, and
	// only when needed.
	inline bool set(std::span<std::uint32_t> table, unsigned object, unsigned lamp_number, unsigned lamps, bool on) noexcept
	{
		if (object >= scene_objects || lamp_number >= lamps || lamps > maximum_lamps || table.size() < table_words(lamps)) return false;
		const auto bit = bit_index(object, lamp_number, lamps);
		const std::atomic_ref<std::uint32_t> word(table[bit / 32]);
		const auto mask = std::uint32_t{1} << (bit % 32);
		if (((word.load(std::memory_order_relaxed) & mask) != 0) == on) return true;
		if (on) word.fetch_or(mask, std::memory_order_relaxed);
		else word.fetch_and(~mask, std::memory_order_relaxed);
		return true;
	}
}
