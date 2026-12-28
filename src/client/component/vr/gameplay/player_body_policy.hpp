#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace vr::gameplay::player_body
{
	// Which loaded model can stand in for the player. Levels load different sets:
	// some include a first-person "viewbody", others only squad members. The hand
	// model names the player's current outfit. Zero means unsuitable.
	inline int model_score(std::string_view hands, std::string_view model) noexcept
	{
		const auto has = [](std::string_view text, std::string_view part) { return text.find(part) != text.npos; };
		for (const auto word : {"injured", "wet", "blood", "dead", "gib", "shadow", "complete", "lowpoly", "_lod", "dog"})
			if (has(model, word)) return 0;
		if (model.starts_with("h2_")) model.remove_prefix(3);
		const bool first_person = model.starts_with("viewbody_");
		if (!first_person && !model.starts_with("body_")) return 0;
		constexpr std::array families{
			std::string_view{"us_army"}, std::string_view{"tf141"}, std::string_view{"arctic"}, std::string_view{"udt"},
			std::string_view{"seal"}, std::string_view{"marine"}, std::string_view{"ranger"}, std::string_view{"desert"},
			std::string_view{"forest"}, std::string_view{"airport"}};
		bool friendly{};
		int score = first_person ? 50 : 20;
		for (std::size_t i = 0; i < families.size(); ++i)
		{
			if (!has(model, families[i])) continue;
			// Climate words also describe enemy outfits.
			friendly |= i < 2 || (i >= 3 && i < 7);
			if (has(hands, families[i])) score += 40;
		}
		for (const auto word : {"opfor", "airborne", "russian", "militia", "spetsnaz", "civ", "prisoner"})
			if (has(model, word)) friendly = false;
		return first_person || friendly ? score : 0;
	}

	// Native shadow views reject objects flagged as first-person (bit 24) or as
	// not casting (bit 6). Find that 32-bit operand near a reviewed instruction.
	// Ambiguous or missing bytes are left alone.
	inline constexpr std::uint32_t shadow_rejection_mask = 0x01000040;
	inline std::optional<std::size_t> find_shadow_mask(std::span<const std::uint8_t> code) noexcept
	{
		constexpr std::array<std::uint8_t, 4> operand{0x40, 0, 0, 0x01};
		std::optional<std::size_t> found;
		for (std::size_t i = 1; i + operand.size() <= code.size(); ++i)
			if (std::equal(operand.begin(), operand.end(), code.begin() + static_cast<std::ptrdiff_t>(i)))
			{
				if (found) return std::nullopt;
				found = i;
			}
		return found;
	}
}
