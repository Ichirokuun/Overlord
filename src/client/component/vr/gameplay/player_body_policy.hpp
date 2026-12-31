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
	// Mods add player models under their own names, e.g. "h2_gfl_ump9_viewhands"
	// with "h2_gfl_ump9_viewbody". The hand model is the one the script selected,
	// so a body sharing its name is the player's own. Zero means no relation.
	inline int counterpart_score(std::string_view hands, std::string_view model) noexcept
	{
		constexpr auto none = std::string_view::npos;
		constexpr std::string_view marker{"viewhands"}, viewbody{"viewbody"}, body{"body"}, player{"_player"};
		for (auto* name : {&hands, &model}) if (name->starts_with("h2_")) name->remove_prefix(3);
		const auto split = hands.find(marker);
		if (split == none) return 0;
		const auto before = hands.substr(0, split);
		auto after = hands.substr(split + marker.size());
		if (after == player || after.starts_with("_player_")) after.remove_prefix(player.size());
		if (before.empty() && after.empty()) return 0;

		// The same name with the other body part.
		if (model.starts_with(before))
			for (const auto part : {viewbody, body})
				if (auto rest = model.substr(before.size()); rest.starts_with(part) && rest.substr(part.size()) == after)
					return part == viewbody ? 200 : 180;

		// Otherwise a body naming the same character, e.g. with an outfit suffix.
		// Native hands are named by climate or unit, which also describe others.
		if (before.empty() || model.find(body) == none) return 0;
		const auto named = [&](std::string_view word)
		{
			for (auto at = model.find(word); at != none; at = model.find(word, at + 1))
				if ((!at || model[at - 1] == '_') && (at + word.size() == model.size() || model[at + word.size()] == '_')) return true;
			return false;
		};
		for (auto text : {before, after})
			while (!text.empty())
			{
				const auto end = text.find('_');
				if (const auto word = text.substr(0, end); !word.empty() && !named(word)) return 0;
				text.remove_prefix(end == none ? text.size() : end + 1);
			}
		return model.find(viewbody) != none ? 120 : 110;
	}

	// Which loaded model can stand in for the player. Levels load different sets:
	// some include a first-person "viewbody", others only squad members. The hand
	// model names the player's current outfit. Zero means unsuitable.
	inline int model_score(std::string_view hands, std::string_view model) noexcept
	{
		const auto has = [](std::string_view text, std::string_view part) { return text.find(part) != text.npos; };
		const int counterpart = counterpart_score(hands, model);
		if (counterpart >= 180) return counterpart; // Even an outfit called "wet" or "shadow".
		for (const auto word : {"injured", "wet", "blood", "dead", "gib", "shadow", "complete", "lowpoly", "_lod", "dog"})
			if (has(model, word)) return 0;
		if (counterpart) return counterpart;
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

	// The head for a soldier's shadow. Squad members' heads share the outfit words
	// of the hand model. Any friendly head is better than none.
	inline int native_head_score(std::string_view hands, std::string_view model) noexcept
	{
		const auto has = [](std::string_view text, std::string_view part) { return text.find(part) != text.npos; };
		if (model.starts_with("h2_")) model.remove_prefix(3);
		if (!model.starts_with("head_")) return 0;
		for (const auto word : {"injured", "wet", "blood", "dead", "gib", "shadow", "complete", "lowpoly", "_lod", "dog", "burn", "corpse",
			"opfor", "airborne", "russian", "militia", "spetsnaz", "civ", "prisoner", "arab", "makarov", "shepherd"})
			if (has(model, word)) return 0;
		int score = 1;
		for (const auto word : {"us_army", "tf141", "arctic", "udt", "seal", "marine", "ranger", "desert", "forest", "airport"})
			if (has(model, word)) score += has(hands, word) ? 40 : 10;
		return score;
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
