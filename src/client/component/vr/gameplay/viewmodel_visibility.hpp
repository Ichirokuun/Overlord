#pragma once
#include <string_view>
#include <span>
namespace game { struct XModel; struct XSurface; }
#include <array>
#include "viewmodel_policy.hpp"
#include <optional>
#include <string>

namespace vr::gameplay::weapons::viewmodel_visibility
{
	// Main asset-owner preparation; read-only source metadata, immutable GPU subset.
	bool prepare_skinned_part(game::XModel* model,std::string_view bone,bool subtree = false);
	bool prepare_skinned_parts(game::XModel* model,std::span<const std::string_view> bones,bool subtree);
	// Where the closed sleeves of a hands model begin past its shoulders (left, right).
	std::array<std::optional<float>,2> sleeve_starts(game::XModel* hands);
	// Ends a visible body's sleeves `ends` past its shoulders and drops the rest of
	// its arms. Publish `mask` as skinned_groups to use it. complete: everything past
	// the ends is gone; otherwise note names the first surface which kept it. If that
	// is a sleeve, nothing is trimmed and the pose has to draw it back by `pull`.
	struct trimmed_body { bool ready{}, complete{}; part_mask mask{}; std::array<float,2> ends{}, pull{}; std::string note; };
	trimmed_body prepare_trimmed_body(game::XModel* body,const std::array<std::optional<float>,2>& tracked_starts);
	struct skin_state {const void* object{};float model_scale{1.f};bool size_failed{};};
	skin_state skin_object(const void* object) noexcept;
	void restore_skin_object(skin_state) noexcept;
	// One assembled visibility snapshot per solved viewmodel pose. Producers
	// combine cosmetic/interaction masks before publish; this renderer knows
	// nothing about ammo, gestures, weapons' native identities or grip actions.
	bool ready(part_visibility mode) noexcept;
	void publish(const void* object, const void* matrices, std::uint32_t epoch,
		const part_mask& bits, part_visibility mode, int omitted_arm_root = -1,
		const std::array<const game::XSurface*,8>& hidden_surfaces = {}) noexcept;
	std::string status();
}
